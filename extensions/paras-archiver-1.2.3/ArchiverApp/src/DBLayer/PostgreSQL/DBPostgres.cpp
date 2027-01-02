// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file DBPostgres.cpp
 * @brief DBLayer backend "postgresql": PostgreSQL 10 or newer (TimescaleDB
 *        optional).
 *
 * storage.uri  postgresql://user[:password]\@host[:port]/database
 *              (password also from storage.password or PGPASSWORD)
 * storage.collection (default "samples") names the table; it may carry a
 * schema ("archive.samples"). Created on first connection:
 *
 *   \<table>            one row per archived event
 *     pv text, t timestamptz, t_ns bigint (EPICS time, ns since 1970),
 *     event text, acquisition text, protocol text, archiver text,
 *     kind text ('number' | 'string' | 'enum' | 'none'), is_array boolean,
 *     value_num float8          numeric scalar
 *     value_array float8[]      waveform (numeric array), natively queryable
 *     value_json jsonb          strings, string arrays, enums {index, choice}
 *     severity smallint, status smallint, message text (NULL: no alarm),
 *     type_id text, structure jsonb, waveform_ref jsonb,
 *     received_ms bigint, ioc_time boolean
 *     index (pv, t_ns)
 *   \<table>_pvs        pv text primary key, protocol, first_ns, last_ns
 *   \<table>_snapshots  id text primary key, name, comment, author,
 *                      created_ns, at_ns, count, doc jsonb (the whole snapshot)
 *
 * With storage.timescale and the timescaledb extension installed in the
 * database, \<table> becomes a hypertable on t.
 *
 * Example queries:
 *   SELECT t, value_num FROM samples WHERE pv = 'LLRF:CAV1:FPWR' AND t > now() - interval '1 hour' ORDER BY t_ns;
 *   SELECT t, value_array[1:16] FROM samples WHERE pv = 'BPM:01:WAVEFORM' ORDER BY t_ns DESC LIMIT 1;
 */
#include "DBLayer.h"
#include "DBJson.h"
#include "PgClient.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>

namespace paras {
namespace db {

namespace {

const char* const kColumns =
    "pv, t_ns, event, acquisition, protocol, archiver, kind, is_array, value_num, value_array, value_json, "
    "severity, status, message, type_id, structure, waveform_ref, received_ms, ioc_time";

/** @brief A double as an SQL literal (NaN and infinities quoted). */
std::string floatLiteral(double v)
{
    return std::isfinite(v) ? numberText(v) : (std::isnan(v) ? "'NaN'" : (v > 0 ? "'Infinity'" : "'-Infinity'"));
}

/** @brief A waveform as a PostgreSQL float8[] literal: '{1,2,3}'. */
std::string arrayLiteral(const std::vector<double>& values)
{
    std::string out = "'{";
    out.reserve(values.size() * 12 + 16);
    for(std::size_t i = 0; i < values.size(); ++i)
    {
        if(i)
            out += ',';
        out += numberText(values[i]);       // NaN, Infinity are valid float8 array elements
    }
    out += "}'::float8[]";
    return out;
}

/**
 * @brief Parse a PostgreSQL float array "{1,2,3}".
 *
 * @return false when it is not one
 */
bool parseArray(const std::string& text, std::vector<double>& out)
{
    out.clear();
    if(text.size() < 2 || text[0] != '{' || text[text.size() - 1] != '}')
        return false;
    std::size_t start = 1;
    const std::size_t end = text.size() - 1;
    if(start == end)
        return true;
    while(start <= end)
    {
        std::size_t comma = text.find(',', start);
        if(comma == std::string::npos || comma > end)
            comma = end;
        const std::string item = text.substr(start, comma - start);
        if(item == "NULL" || item == "NaN")
            out.push_back(std::numeric_limits<double>::quiet_NaN());
        else if(item == "Infinity")
            out.push_back(std::numeric_limits<double>::infinity());
        else if(item == "-Infinity")
            out.push_back(-std::numeric_limits<double>::infinity());
        else
            out.push_back(std::strtod(item.c_str(), 0));
        start = comma + 1;
    }
    return true;
}

/** @brief A PostgreSQL float text (NaN and infinities included). */
double parseFloat(const std::string& text)
{
    if(text == "NaN")
        return std::numeric_limits<double>::quiet_NaN();
    if(text == "Infinity")
        return std::numeric_limits<double>::infinity();
    if(text == "-Infinity")
        return -std::numeric_limits<double>::infinity();
    return std::strtod(text.c_str(), 0);
}

/** @brief A time as an SQL timestamptz literal (UTC, microseconds). */
std::string timestampLiteral(TimeNs t)
{
    char buf[64];
    const long long seconds = static_cast<long long>(t >= 0 ? t / 1000000000 : -((-t + 999999999) / 1000000000));
    const long long micros = static_cast<long long>((t - seconds * 1000000000LL) / 1000);
    std::snprintf(buf, sizeof buf, "to_timestamp(%lld.%06lld)", seconds, micros);
    return buf;
}

/**
 * @brief The PostgreSQL store (optionally TimescaleDB): a samples table, a PV
 *        table and a snapshot table, over its own wire-protocol client.
 */
class PostgresStore : public IArchiveStore
{
public:
    /**
     * @brief A store for `c` on the server `uri`, with the samples table
     *        `table` (connects on first use).
     */
    PostgresStore(const StoreConfig& c, const Uri& uri, const std::string& table)
        : config_(c), uri_(uri), table_(table), pvsTable_(), snapsTable_(), indexName_(), client_(), prepared_(false)
    {
        /* Derived names; identifier() accepted the base name already. */
        PgClient::identifier(tableBase() + "_pvs", pvsTable_);
        PgClient::identifier(tableBase() + "_snapshots", snapsTable_);
        std::string plain = config_.collection;
        std::replace(plain.begin(), plain.end(), '.', '_');
        indexName_ = "\"" + plain + "_pv_t\"";
        user_ = uri_.user;
        if(user_.empty())
            if(const char* u = std::getenv("PGUSER"))
                user_ = u;
        if(user_.empty())
            if(const char* u = std::getenv("USER"))
                user_ = u;
        password_ = !config_.password.empty() ? config_.password : uri_.password;
        if(password_.empty() && !uri_.hasPassword)
            if(const char* p = std::getenv("PGPASSWORD"))
                password_ = p;
        database_ = !uri_.path.empty() ? uri_.path : config_.database;
    }

    std::string describe() const override
    {
        return "PostgreSQL " + user_ + "@" + uri_.host + ":" + std::to_string(port()) + "/" + database_ + " table " +
               config_.collection + (client_.serverVersion().empty() ? "" : " (server " + client_.serverVersion() + ")");
    }

    bool write(const std::vector<Sample>& batch, std::string& error) override
    {
        if(batch.empty())
            return true;
        if(!ready(error))
            return false;
        /* One simple-query message is one transaction: the batch is stored
         * completely or not at all. Statements of about 4 MB each. */
        std::string sql;
        std::string values;
        std::size_t rows = 0;
        struct Span { TimeNs first, last; std::string protocol; };
        std::vector<std::pair<std::string, Span> > spans;
        for(std::size_t i = 0; i < batch.size(); ++i)
        {
            const Sample& s = batch[i];
            if(rows > 0)
                values += ",\n";
            appendRow(values, s);
            ++rows;
            bool known = false;
            for(std::size_t k = 0; k < spans.size(); ++k)
                if(spans[k].first == s.pv)
                {
                    spans[k].second.first = std::min(spans[k].second.first, s.time);
                    spans[k].second.last = std::max(spans[k].second.last, s.time);
                    known = true;
                    break;
                }
            if(!known)
            {
                Span sp = {s.time, s.time, s.protocol};
                spans.push_back(std::make_pair(s.pv, sp));
            }
            if(values.size() > 4 * 1024 * 1024 || i + 1 == batch.size())
            {
                sql += "INSERT INTO " + table_ + " (t, " + kColumns + ") VALUES\n" + values + ";\n";
                values.clear();
                rows = 0;
            }
        }
        sql += "INSERT INTO " + pvsTable_ + " (pv, protocol, first_ns, last_ns) VALUES ";
        for(std::size_t k = 0; k < spans.size(); ++k)
        {
            if(k)
                sql += ',';
            sql += "(" + PgClient::literal(spans[k].first) + "," + PgClient::literal(spans[k].second.protocol) + "," +
                   std::to_string(spans[k].second.first) + "," + std::to_string(spans[k].second.last) + ")";
        }
        // "Upsert": insert the PV into the PV table, or, if it is there already,
        // widen its first/last time. Keeps a list of archived PVs without a slow
        // SELECT DISTINCT over all samples.
        sql += " ON CONFLICT (pv) DO UPDATE SET protocol = EXCLUDED.protocol, "
               "first_ns = LEAST(" + pvsTable_ + ".first_ns, EXCLUDED.first_ns), "
               "last_ns = GREATEST(" + pvsTable_ + ".last_ns, EXCLUDED.last_ns);";
        if(!client_.exec(sql, error))
        {
            dropIfLost();
            return false;
        }
        return true;
    }

    bool listPVs(std::vector<std::string>& pvs, std::string& error) override
    {
        pvs.clear();
        std::vector<PgResult> r;
        if(!run("SELECT pv FROM " + pvsTable_ + " ORDER BY pv", r, error))
            return false;
        if(!r.empty())
            for(std::size_t i = 0; i < r[0].rows.size(); ++i)
                pvs.push_back(r[0].rows[i][0]);
        return true;
    }

    bool history(const HistoryQuery& q, std::vector<Sample>& out, std::string& error) override
    {
        out.clear();
        std::string sql = std::string("SELECT ") + kColumns + " FROM " + table_ + " WHERE pv = " +
                          PgClient::literal(q.pv);
        if(q.start != kTimeMin)
            sql += " AND t_ns >= " + std::to_string(q.start);
        if(q.end != kTimeMax)
            sql += " AND t_ns <= " + std::to_string(q.end);
        if(q.valuesOnly)
            sql += " AND event = 'value'";
        sql += " ORDER BY t_ns";
        if(q.limit > 0)
            sql += " LIMIT " + std::to_string(q.limit + q.limit / 8 + 8);   // room for duplicates
        std::vector<PgResult> r;
        if(!run(sql, r, error))
            return false;
        if(!r.empty() && !rowsToSamples(r[0], out, error))
            return false;
        removeDuplicates(out);
        if(q.limit > 0 && out.size() > q.limit)
            out.resize(q.limit);
        return true;
    }

    bool latest(const std::string& pv, TimeNs at, Sample& out, bool& found, std::string& error) override
    {
        found = false;
        std::vector<PgResult> r;
        if(!run(std::string("SELECT ") + kColumns + " FROM " + table_ + " WHERE pv = " + PgClient::literal(pv) +
                    " AND event = 'value' AND t_ns <= " + std::to_string(at) + " ORDER BY t_ns DESC LIMIT 1",
                r, error))
            return false;
        std::vector<Sample> samples;
        if(!r.empty() && !rowsToSamples(r[0], samples, error))
            return false;
        if(!samples.empty())
        {
            out = samples[0];
            found = true;
        }
        return true;
    }

    bool saveSnapshot(const Snapshot& snapIn, std::string& id, std::string& error) override
    {
        Snapshot snap = snapIn;
        if(snap.info.id.empty())
            snap.info.id = newSnapshotId(snap.info.created);
        const std::string sql =
            "INSERT INTO " + snapsTable_ + " (id, name, comment, author, created_ns, at_ns, count, doc) VALUES (" +
            PgClient::literal(snap.info.id) + "," + PgClient::literal(snap.info.name) + "," +
            PgClient::literal(snap.info.comment) + "," + PgClient::literal(snap.info.author) + "," +
            std::to_string(snap.info.created) + "," + std::to_string(snap.info.at) + "," +
            std::to_string(snap.values.size()) + "," + PgClient::literal(encodeSnapshot(snap)) + "::jsonb)";
        std::vector<PgResult> r;
        if(!run(sql, r, error))
            return false;
        id = snap.info.id;
        return true;
    }

    bool listSnapshots(const std::string& name, std::vector<SnapshotInfo>& out, std::string& error) override
    {
        out.clear();
        std::string sql = "SELECT id, name, comment, author, created_ns, at_ns, count FROM " + snapsTable_;
        if(!name.empty())
            sql += " WHERE name = " + PgClient::literal(name);
        sql += " ORDER BY created_ns DESC";
        std::vector<PgResult> r;
        if(!run(sql, r, error))
            return false;
        if(r.empty())
            return true;
        for(std::size_t i = 0; i < r[0].rows.size(); ++i)
        {
            const std::vector<std::string>& row = r[0].rows[i];
            SnapshotInfo info;
            info.id = row[0];
            info.name = row[1];
            info.comment = row[2];
            info.author = row[3];
            info.created = std::strtoll(row[4].c_str(), 0, 10);
            info.at = std::strtoll(row[5].c_str(), 0, 10);
            info.count = static_cast<std::size_t>(std::strtoul(row[6].c_str(), 0, 10));
            out.push_back(info);
        }
        return true;
    }

    bool loadSnapshot(const std::string& id, Snapshot& out, bool& found, std::string& error) override
    {
        found = false;
        std::vector<PgResult> r;
        if(!run("SELECT doc::text, created_ns, at_ns FROM " + snapsTable_ + " WHERE id = " + PgClient::literal(id), r,
                error))
            return false;
        if(r.empty() || r[0].rows.empty())
            return true;
        if(!decodeSnapshot(r[0].rows[0][0], out, error))
            return false;
        /* The exact integers (jsonb keeps them, but the JSON reader reads doubles). */
        out.info.created = std::strtoll(r[0].rows[0][1].c_str(), 0, 10);
        out.info.at = std::strtoll(r[0].rows[0][2].c_str(), 0, 10);
        found = true;
        return true;
    }

private:
    /** @brief The server port (default 5432). */
    uint16_t port() const { return uri_.port != 0 ? uri_.port : 5432; }
    /** @brief The base name of the tables. */
    std::string tableBase() const { return config_.collection; }

    /**
     * @brief After a failed statement, check whether the connection itself is
     *        gone; the next call (ready()) then reconnects.
     *
     * The writer's retry and spool logic needs nothing more.
     */
    void dropIfLost()
    {
        /* A server-side error (bad data) leaves the connection usable; a lost
         * connection is closed by the client and reopened on the next call. */
        if(!client_.isOpen())
            prepared_ = false;
    }

    /**
     * @brief Run `sql`, connecting first if needed.
     *
     * @return false with `error`
     */
    bool run(const std::string& sql, std::vector<PgResult>& r, std::string& error)
    {
        if(!ready(error))
            return false;
        if(!client_.query(sql, r, error))
        {
            dropIfLost();
            return false;
        }
        return true;
    }

    /**
     * @brief Connect if not connected, and on the first connection create the
     *        tables and index if they do not exist.
     */
    bool ready(std::string& error)
    {
        if(client_.isOpen() && prepared_)
            return true;
        const int timeoutMs = static_cast<int>(config_.timeoutSeconds * 1000);
        if(!client_.isOpen() &&
           !client_.connect(uri_.host, port(), user_, password_, database_, timeoutMs, error))
            return false;
        std::string sql =
            "CREATE TABLE IF NOT EXISTS " + table_ + " ("
            " pv text NOT NULL, t timestamptz NOT NULL, t_ns bigint NOT NULL,"
            " event text NOT NULL, acquisition text, protocol text, archiver text,"
            " kind text NOT NULL, is_array boolean NOT NULL DEFAULT false,"
            " value_num double precision, value_array double precision[], value_json jsonb,"
            " severity smallint, status smallint, message text, type_id text,"
            " structure jsonb, waveform_ref jsonb, received_ms bigint, ioc_time boolean);\n"
            "CREATE INDEX IF NOT EXISTS " + indexName_ + " ON " + table_ + " (pv, t_ns);\n"
            "CREATE TABLE IF NOT EXISTS " + pvsTable_ + " (pv text PRIMARY KEY, protocol text,"
            " first_ns bigint, last_ns bigint);\n"
            "CREATE TABLE IF NOT EXISTS " + snapsTable_ + " (id text PRIMARY KEY, name text, comment text,"
            " author text, created_ns bigint NOT NULL, at_ns bigint NOT NULL, count integer, doc jsonb NOT NULL);";
        if(!client_.exec(sql, error))
        {
            error = "creating the archive tables: " + error;
            client_.close();
            return false;
        }
        if(config_.timescale)
        {
            std::vector<PgResult> r;
            if(client_.query("SELECT 1 FROM pg_extension WHERE extname = 'timescaledb'", r, error) && !r.empty() &&
               !r[0].rows.empty())
            {
                std::string ignored;
                client_.exec("SELECT create_hypertable(" + PgClient::literal(config_.collection) +
                                 ", 't', if_not_exists => TRUE, migrate_data => TRUE)",
                             ignored);
            }
        }
        prepared_ = true;
        return true;
    }

    /**
     * @brief One sample as one row of the INSERT.
     *
     * The value goes into the column that suits it: value_num (number),
     * value_array (waveform) or value_json (strings, enums); the others stay
     * NULL.
     */
    static void appendRow(std::string& out, const Sample& s)
    {
        out += '(';
        out += timestampLiteral(s.time);
        out += ',';
        out += PgClient::literal(s.pv);
        out += ',';
        out += std::to_string(s.time);
        out += ',';
        out += PgClient::literal(s.event);
        out += ',';
        out += s.acquisition.empty() ? std::string("NULL") : PgClient::literal(s.acquisition);
        out += ',';
        out += PgClient::literal(s.protocol);
        out += ',';
        out += PgClient::literal(s.archiver);
        out += ',';
        switch(s.kind)
        {
        case Sample::NUMBER: out += "'number'"; break;
        case Sample::STRING: out += "'string'"; break;
        case Sample::ENUM: out += "'enum'"; break;
        default: out += "'none'"; break;
        }
        out += s.array ? ",true," : ",false,";
        /* value_num, value_array, value_json */
        if(s.kind == Sample::NUMBER && !s.array && s.numbers.size() == 1)
            out += floatLiteral(s.numbers[0]) + ",NULL,NULL";
        else if(s.kind == Sample::NUMBER)
            out += "NULL," + arrayLiteral(s.numbers) + ",NULL";
        else if(s.kind == Sample::STRING || s.kind == Sample::ENUM)
            out += "NULL,NULL," + PgClient::literal(s.valueJson()) + "::jsonb";
        else
            out += "NULL,NULL,NULL";
        if(s.hasAlarm)
            out += "," + std::to_string(s.severity) + "," + std::to_string(s.status) + "," + PgClient::literal(s.message);
        else
            out += ",NULL,NULL,NULL";
        out += ',';
        out += s.typeId.empty() ? std::string("NULL") : PgClient::literal(s.typeId);
        out += ',';
        out += s.structureJson.empty() ? std::string("NULL") : PgClient::literal(s.structureJson) + "::jsonb";
        out += ',';
        out += s.waveformRefJson.empty() ? std::string("NULL") : PgClient::literal(s.waveformRefJson) + "::jsonb";
        out += ',';
        out += std::to_string(s.receivedMs);
        out += s.iocTime ? ",true" : ",false";
        out += ')';
    }

    /**
     * @brief t: the timestamptz column, from t_ns (kept separately for SQL
     *        users).
     */
    static bool rowsToSamples(const PgResult& r, std::vector<Sample>& out, std::string& error)
    {
        for(std::size_t i = 0; i < r.rows.size(); ++i)
        {
            const std::vector<std::string>& c = r.rows[i];
            const std::vector<bool>& null = r.nulls[i];
            if(c.size() < 19)
            {
                error = "PostgreSQL: unexpected result columns";
                return false;
            }
            Sample s;
            s.pv = c[0];
            s.time = std::strtoll(c[1].c_str(), 0, 10);
            s.event = c[2];
            s.acquisition = null[3] ? std::string() : c[3];
            s.protocol = c[4];
            s.archiver = c[5];
            const std::string& kind = c[6];
            s.array = c[7] == "t";
            if(kind == "number")
            {
                s.kind = Sample::NUMBER;
                if(!null[8])
                    s.numbers.assign(1, parseFloat(c[8]));
                else if(!null[9])
                    parseArray(c[9], s.numbers);
            }
            else if(kind == "string" || kind == "enum")
            {
                std::string err;
                if(null[10] || !s.setValueJson(c[10], err))
                {
                    error = "PostgreSQL: bad value_json of " + s.pv + ": " + err;
                    return false;
                }
                s.array = s.array && s.kind == Sample::STRING;
            }
            s.hasAlarm = !null[11];
            if(s.hasAlarm)
            {
                s.severity = std::atoi(c[11].c_str());
                s.status = null[12] ? 0 : std::atoi(c[12].c_str());
                s.message = null[13] ? std::string() : c[13];
            }
            s.typeId = null[14] ? std::string() : c[14];
            s.structureJson = null[15] ? std::string() : c[15];
            s.waveformRefJson = null[16] ? std::string() : c[16];
            s.receivedMs = null[17] ? 0 : std::strtoll(c[17].c_str(), 0, 10);
            s.iocTime = c[18] == "t";
            out.push_back(s);
        }
        return true;
    }

    StoreConfig config_;
    Uri uri_;
    std::string table_;
    std::string pvsTable_;
    std::string snapsTable_;
    std::string indexName_;
    std::string user_;
    std::string password_;
    std::string database_;
    PgClient client_;
    bool prepared_;
};

} // namespace

/**
 * @brief Create a PostgreSQL store (default
 *        postgresql://localhost/\\<database>).
 *
 * @return null with `error`
 */
std::unique_ptr<IArchiveStore> createPostgresStore(const StoreConfig& config, std::string& error)
{
    const std::string text = config.uri.empty() ? std::string("postgresql://localhost/") + config.database : config.uri;
    Uri uri;
    if(!parseUri(text, uri, error))
        return std::unique_ptr<IArchiveStore>();
    if(uri.scheme != "postgresql" && uri.scheme != "postgres")
    {
        error = "postgresql: storage.uri must start with postgresql:// (" + redactUri(text) + ")";
        return std::unique_ptr<IArchiveStore>();
    }
    std::string table;
    if(!PgClient::identifier(config.collection, table) || config.collection.size() > 50)
    {
        error = "postgresql: table name '" + config.collection +
                "' must be letters, digits and _ (optionally schema.table), at most 50 characters";
        return std::unique_ptr<IArchiveStore>();
    }
    StoreConfig c = config;
    if(c.timeoutSeconds <= 0)
        c.timeoutSeconds = 10.0;
    return std::unique_ptr<IArchiveStore>(new PostgresStore(c, uri, table));
}

} // namespace db
} // namespace paras
