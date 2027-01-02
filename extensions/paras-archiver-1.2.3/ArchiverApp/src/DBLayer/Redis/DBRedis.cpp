// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file DBRedis.cpp
 * @brief DBLayer backend "redis": Redis 5 or newer, one stream per PV.
 *
 * storage.uri     redis://[user[:password]@]host[:port][/db]   (default redis://localhost:6379/0;
 *                 password also from storage.password or REDISCLI_AUTH)
 * storage.prefix  key prefix (default "paras")
 * storage.max_length  approximate maximum entries kept per PV (0: all)
 *
 * Keys:
 *   \<prefix>:s:\<pv>          STREAM, one entry per archived event; entry ID
 *                            \<ms of the EPICS time>-\<seq>, so XRANGE by time
 *                            works directly (redis-cli XREVRANGE paras:s:X + - COUNT 1)
 *   \<prefix>:pvs             SET of archived PV names
 *   \<prefix>:snap:\<id>       STRING, a MASAR snapshot (JSON)
 *   \<prefix>:snapinfo:\<id>   HASH name, comment, author, created_ns, at_ns, count
 *   \<prefix>:snaps           ZSET of snapshot ids by creation time (ms)
 *
 * Stream entry fields:
 *   t   EPICS time, ns since 1970        ev   event        acq  acquisition
 *   p   protocol    a  archiver          k    kind: num | arr | str | enum | none
 *   v   value: number text, string, or JSON (string arrays, enums)
 *   wf  waveform: n x float64 little-endian, binary (kind "arr")
 *   sev, stat, msg  alarm (absent: not recorded)
 *   type, st (structure JSON), ref (HDF5 reference JSON), rcv (ms), ts (ioc | received)
 *
 * Stream IDs must grow. An event whose IOC time is older than the PV's last
 * entry (a time stamp going backwards) gets the last entry's millisecond;
 * its true time stays in "t". Time-range reads use the IDs, so such an
 * event can be found up to the jump later than its time stamp says.
 */
#include "DBLayer.h"
#include "DBJson.h"
#include "RespClient.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <map>

namespace paras {
namespace db {

namespace {

/**
 * @brief A Redis stream entry ID is "\<ms>-\<seq>".
 *
 * Using the EPICS time in ms as the ID makes XRANGE a time-range query.
 */
struct StreamId
{
    uint64_t ms;
    uint64_t seq;
    /** @brief ID 0-0. */
    StreamId() : ms(0), seq(0) {}
    /** @brief ID `m`-`s`. */
    StreamId(uint64_t m, uint64_t s) : ms(m), seq(s) {}
    /** @brief The ID as "\\<ms>-\\<seq>". */
    std::string text() const { return std::to_string(ms) + "-" + std::to_string(seq); }
    /**
     * @brief Parse "\\<ms>-\\<seq>".
     *
     * @return false when it is not an ID
     */
    static bool parse(const std::string& t, StreamId& id)
    {
        const std::size_t dash = t.find('-');
        if(dash == std::string::npos)
            return false;
        id.ms = std::strtoull(t.substr(0, dash).c_str(), 0, 10);
        id.seq = std::strtoull(t.substr(dash + 1).c_str(), 0, 10);
        return true;
    }
};

/**
 * @brief A waveform as raw little-endian float64 bytes: compact and fast
 *        compared with a text list.
 */
std::string packDoubles(const std::vector<double>& v)
{
    std::string out(v.size() * 8, '\0');
    for(std::size_t i = 0; i < v.size(); ++i)
    {
        uint64_t bits;
        std::memcpy(&bits, &v[i], 8);
        for(int b = 0; b < 8; ++b)
            out[i * 8 + b] = static_cast<char>((bits >> (8 * b)) & 0xff);
    }
    return out;
}

/** @brief Unpack little-endian doubles (8 bytes each). */
void unpackDoubles(const std::string& s, std::vector<double>& v)
{
    v.resize(s.size() / 8);
    for(std::size_t i = 0; i < v.size(); ++i)
    {
        uint64_t bits = 0;
        for(int b = 0; b < 8; ++b)
            bits |= static_cast<uint64_t>(static_cast<unsigned char>(s[i * 8 + b])) << (8 * b);
        std::memcpy(&v[i], &bits, 8);
    }
}

/** @brief `t` in ms, rounded down (also for negative times). */
int64_t floorMs(TimeNs t)
{
    int64_t q = t / 1000000;
    if(t % 1000000 != 0 && t < 0)
        --q;
    return q;
}

/**
 * @brief The Redis store: one stream per PV (entry ID = time in ms), snapshots
 *        in hashes.
 */
class RedisStore : public IArchiveStore
{
public:
    /** @brief A store for `c` on the server `uri` (connects on first use). */
    RedisStore(const StoreConfig& c, const Uri& uri) : config_(c), uri_(uri), client_(), lastIds_()
    {
        password_ = !config_.password.empty() ? config_.password : uri_.password;
        if(password_.empty() && !uri_.hasPassword)
            if(const char* p = std::getenv("REDISCLI_AUTH"))
                password_ = p;
    }

    std::string describe() const override
    {
        return "Redis " + uri_.host + ":" + std::to_string(port()) + "/" + (uri_.path.empty() ? "0" : uri_.path) +
               " prefix " + config_.prefix;
    }

    /**
     * @brief Each sample becomes an XADD to its PV's stream, all sent in one
     *        pipeline (many commands, one round trip) inside MULTI ...
     *
     * EXEC, so Redis applies the batch as one. Stream IDs must grow, so the
     * last ID of each PV is fetched once and remembered.
     */
    bool write(const std::vector<Sample>& batch, std::string& error) override
    {
        if(batch.empty())
            return true;
        if(!ready(error))
            return false;
        /* The last entry ID of every PV not seen yet (one round trip). */
        std::vector<std::string> unknown;
        for(std::size_t i = 0; i < batch.size(); ++i)
            if(lastIds_.find(batch[i].pv) == lastIds_.end() &&
               std::find(unknown.begin(), unknown.end(), batch[i].pv) == unknown.end())
                unknown.push_back(batch[i].pv);
        if(!unknown.empty())
        {
            std::vector<RespCommand> q;
            for(std::size_t i = 0; i < unknown.size(); ++i)
                q.push_back(RespCommand{"XREVRANGE", streamKey(unknown[i]), "+", "-", "COUNT", "1"});
            std::vector<RespReply> r;
            if(!client_.pipeline(q, r, error))
                return fail();
            for(std::size_t i = 0; i < unknown.size(); ++i)
            {
                StreamId id;
                if(r[i].type == RespReply::ARRAY && !r[i].items.empty() && !r[i].items[0].items.empty())
                    StreamId::parse(r[i].items[0].items[0].text, id);
                lastIds_[unknown[i]] = id;
            }
        }
        /* MULTI ... EXEC: the batch is applied as one. */
        std::map<std::string, StreamId> ids = lastIds_;
        std::vector<RespCommand> cmds;
        cmds.reserve(batch.size() + 3);
        cmds.push_back(RespCommand{"MULTI"});
        RespCommand sadd{"SADD", config_.prefix + ":pvs"};
        for(std::size_t i = 0; i < batch.size(); ++i)
        {
            const Sample& s = batch[i];
            StreamId& last = ids[s.pv];
            const uint64_t ms = static_cast<uint64_t>(std::max<int64_t>(0, floorMs(s.time)));
            StreamId id = ms > last.ms ? StreamId(ms, 0) : StreamId(last.ms, last.seq + 1);
            if(id.ms == 0 && id.seq == 0)
                id.seq = 1;                                  // 0-0 is not a valid entry ID
            last = id;
            cmds.push_back(xadd(s, id));
            if(std::find(sadd.begin() + 2, sadd.end(), s.pv) == sadd.end())
                sadd.push_back(s.pv);
        }
        cmds.push_back(sadd);
        cmds.push_back(RespCommand{"EXEC"});
        std::vector<RespReply> replies;
        if(!client_.pipeline(cmds, replies, error))
            return fail();
        const RespReply& exec = replies.back();
        for(std::size_t i = 0; i + 1 < replies.size(); ++i)
            if(replies[i].isError())
            {
                error = "Redis: " + replies[i].text;
                lastIds_.clear();
                return false;
            }
        if(exec.type != RespReply::ARRAY)
        {
            error = "Redis: transaction refused (" + exec.text + ")";
            lastIds_.clear();
            return false;
        }
        for(std::size_t i = 0; i < exec.items.size(); ++i)
            if(exec.items[i].isError())
            {
                /* Applied in part: the IDs we assumed are no longer known. */
                error = "Redis: " + exec.items[i].text;
                lastIds_.clear();
                return false;
            }
        lastIds_ = ids;
        return true;
    }

    bool listPVs(std::vector<std::string>& pvs, std::string& error) override
    {
        pvs.clear();
        RespReply r;
        if(!command(RespCommand{"SMEMBERS", config_.prefix + ":pvs"}, r, error))
            return false;
        for(std::size_t i = 0; i < r.items.size(); ++i)
            pvs.push_back(r.items[i].text);
        std::sort(pvs.begin(), pvs.end());
        return true;
    }

    bool history(const HistoryQuery& q, std::vector<Sample>& out, std::string& error) override
    {
        out.clear();
        std::string from = q.start == kTimeMin || q.start < 0 ? std::string("-") : std::to_string(floorMs(q.start));
        const std::string to = q.end == kTimeMax ? std::string("+") : std::to_string(floorMs(q.end)) + "-18446744073709551615";
        const std::size_t page = 1000;
        while(true)
        {
            RespReply r;
            if(!command(RespCommand{"XRANGE", streamKey(q.pv), from, to, "COUNT", std::to_string(page)}, r, error))
                return false;
            StreamId lastId;
            for(std::size_t i = 0; i < r.items.size(); ++i)
            {
                Sample s;
                if(!entryToSample(q.pv, r.items[i], s, lastId))
                    continue;
                if(s.time < q.start || s.time > q.end || (q.valuesOnly && !s.isValue()))
                    continue;
                out.push_back(s);
            }
            if(r.items.size() < page || (q.limit > 0 && out.size() >= q.limit + q.limit / 8 + 8))
                break;
            from = StreamId(lastId.ms, lastId.seq + 1).text();
        }
        std::stable_sort(out.begin(), out.end(), [](const Sample& a, const Sample& b) { return a.time < b.time; });
        removeDuplicates(out);
        if(q.limit > 0 && out.size() > q.limit)
            out.resize(q.limit);
        return true;
    }

    bool latest(const std::string& pv, TimeNs at, Sample& out, bool& found, std::string& error) override
    {
        found = false;
        if(at < 0)
            return true;
        std::string to = std::to_string(floorMs(at)) + "-18446744073709551615";
        const std::size_t page = 64;
        while(true)
        {
            RespReply r;
            if(!command(RespCommand{"XREVRANGE", streamKey(pv), to, "-", "COUNT", std::to_string(page)}, r, error))
                return false;
            StreamId lastId;
            for(std::size_t i = 0; i < r.items.size(); ++i)
            {
                Sample s;
                if(!entryToSample(pv, r.items[i], s, lastId))
                    continue;
                if(s.isValue() && s.time <= at && (!found || s.time > out.time))
                {
                    out = s;
                    found = true;
                }
            }
            /* Entries are in ID order, which is time order except after a
             * time stamp went backwards: finish the page, then stop. */
            if(found || r.items.size() < page)
                return true;
            if(lastId.seq > 0)
                to = StreamId(lastId.ms, lastId.seq - 1).text();
            else if(lastId.ms > 0)
                to = std::to_string(lastId.ms - 1) + "-18446744073709551615";
            else
                return true;
        }
    }

    bool saveSnapshot(const Snapshot& snapIn, std::string& id, std::string& error) override
    {
        Snapshot snap = snapIn;
        if(snap.info.id.empty())
            snap.info.id = newSnapshotId(snap.info.created);
        const std::string& sid = snap.info.id;
        RespReply exists;
        if(!command(RespCommand{"EXISTS", config_.prefix + ":snap:" + sid}, exists, error))
            return false;
        if(exists.integer != 0)
        {
            error = "snapshot " + sid + " exists already (snapshots are not replaced)";
            return false;
        }
        std::vector<RespCommand> cmds;
        cmds.push_back(RespCommand{"MULTI"});
        cmds.push_back(RespCommand{"SET", config_.prefix + ":snap:" + sid, encodeSnapshot(snap)});
        cmds.push_back(RespCommand{"HSET", config_.prefix + ":snapinfo:" + sid, "name", snap.info.name, "comment",
                                   snap.info.comment, "author", snap.info.author, "created_ns",
                                   std::to_string(snap.info.created), "at_ns", std::to_string(snap.info.at), "count",
                                   std::to_string(snap.values.size())});
        cmds.push_back(RespCommand{"ZADD", config_.prefix + ":snaps", std::to_string(floorMs(snap.info.created)), sid});
        cmds.push_back(RespCommand{"EXEC"});
        std::vector<RespReply> r;
        if(!ready(error) || !client_.pipeline(cmds, r, error))
            return fail();
        if(r.back().type != RespReply::ARRAY)
        {
            error = "Redis: snapshot not stored (" + r.back().text + ")";
            return false;
        }
        for(std::size_t i = 0; i < r.back().items.size(); ++i)
            if(r.back().items[i].isError())
            {
                error = "Redis: " + r.back().items[i].text;
                return false;
            }
        id = sid;
        return true;
    }

    bool listSnapshots(const std::string& name, std::vector<SnapshotInfo>& out, std::string& error) override
    {
        out.clear();
        RespReply ids;
        if(!command(RespCommand{"ZREVRANGE", config_.prefix + ":snaps", "0", "-1"}, ids, error))
            return false;
        if(ids.items.empty())
            return true;
        std::vector<RespCommand> q;
        for(std::size_t i = 0; i < ids.items.size(); ++i)
            q.push_back(RespCommand{"HGETALL", config_.prefix + ":snapinfo:" + ids.items[i].text});
        std::vector<RespReply> r;
        if(!client_.pipeline(q, r, error))
            return fail();
        for(std::size_t i = 0; i < r.size(); ++i)
        {
            SnapshotInfo info;
            info.id = ids.items[i].text;
            for(std::size_t k = 0; k + 1 < r[i].items.size(); k += 2)
            {
                const std::string& f = r[i].items[k].text;
                const std::string& v = r[i].items[k + 1].text;
                if(f == "name") info.name = v;
                else if(f == "comment") info.comment = v;
                else if(f == "author") info.author = v;
                else if(f == "created_ns") info.created = std::strtoll(v.c_str(), 0, 10);
                else if(f == "at_ns") info.at = std::strtoll(v.c_str(), 0, 10);
                else if(f == "count") info.count = static_cast<std::size_t>(std::strtoull(v.c_str(), 0, 10));
            }
            if(name.empty() || info.name == name)
                out.push_back(info);
        }
        return true;
    }

    bool loadSnapshot(const std::string& id, Snapshot& out, bool& found, std::string& error) override
    {
        found = false;
        RespReply r;
        if(!command(RespCommand{"GET", config_.prefix + ":snap:" + id}, r, error))
            return false;
        if(r.type != RespReply::BULK)
            return true;
        if(!decodeSnapshot(r.text, out, error))
            return false;
        RespReply info;
        if(command(RespCommand{"HMGET", config_.prefix + ":snapinfo:" + id, "created_ns", "at_ns"}, info, error) &&
           info.items.size() == 2)
        {
            if(info.items[0].type == RespReply::BULK)
                out.info.created = std::strtoll(info.items[0].text.c_str(), 0, 10);
            if(info.items[1].type == RespReply::BULK)
                out.info.at = std::strtoll(info.items[1].text.c_str(), 0, 10);
        }
        found = true;
        return true;
    }

private:
    /** @brief The server port (default 6379). */
    uint16_t port() const { return uri_.port != 0 ? uri_.port : 6379; }
    /** @brief The stream key of PV `pv`: \\<prefix>:s:\\<pv>. */
    std::string streamKey(const std::string& pv) const { return config_.prefix + ":s:" + pv; }

    /**
     * @brief Drop the connection after an error.
     *
     * @return false
     */
    bool fail()
    {
        lastIds_.clear();
        client_.close();
        return false;
    }

    /**
     * @brief Connect and authenticate if not connected.
     *
     * @return false with `error`
     */
    bool ready(std::string& error)
    {
        if(client_.isOpen())
            return true;
        lastIds_.clear();
        if(!client_.connect(uri_.host, port(), static_cast<int>(config_.timeoutSeconds * 1000), error))
            return false;
        RespReply r;
        if(!password_.empty())
        {
            RespCommand auth{"AUTH"};
            if(!uri_.user.empty())
                auth.push_back(uri_.user);
            auth.push_back(password_);
            if(!client_.call(auth, r, error) || r.isError())
            {
                error = "Redis AUTH: " + (r.isError() ? r.text : error);
                client_.close();
                return false;
            }
        }
        if(!uri_.path.empty() && uri_.path != "0")
        {
            if(!client_.call(RespCommand{"SELECT", uri_.path}, r, error) || r.isError())
            {
                error = "Redis SELECT " + uri_.path + ": " + (r.isError() ? r.text : error);
                client_.close();
                return false;
            }
        }
        return true;
    }

    /**
     * @brief Send one command and read its reply; a failure drops the
     *        connection.
     *
     * @return false with `error`
     */
    bool command(const RespCommand& c, RespReply& r, std::string& error)
    {
        if(!ready(error))
            return false;
        if(!client_.call(c, r, error))
            return fail();
        if(r.isError())
        {
            error = "Redis " + c[0] + ": " + r.text;
            return false;
        }
        return true;
    }

    /** @brief The XADD command that stores `s` with the ID `id`. */
    RespCommand xadd(const Sample& s, const StreamId& id) const
    {
        RespCommand c{"XADD", streamKey(s.pv)};
        if(config_.maxLength > 0)
        {
            c.push_back("MAXLEN");
            c.push_back("~");
            c.push_back(std::to_string(config_.maxLength));
        }
        c.push_back(id.text());
        c.push_back("t"); c.push_back(std::to_string(s.time));
        c.push_back("ev"); c.push_back(s.event);
        if(!s.acquisition.empty()) { c.push_back("acq"); c.push_back(s.acquisition); }
        c.push_back("p"); c.push_back(s.protocol);
        c.push_back("a"); c.push_back(s.archiver);
        switch(s.kind)
        {
        case Sample::NUMBER:
            if(s.array)
            {
                c.push_back("k"); c.push_back("arr");
                c.push_back("wf"); c.push_back(packDoubles(s.numbers));
            }
            else
            {
                c.push_back("k"); c.push_back("num");
                c.push_back("v"); c.push_back(s.numbers.empty() ? std::string("NaN") : numberText(s.numbers[0]));
            }
            break;
        case Sample::STRING:
            c.push_back("k"); c.push_back("str");
            c.push_back("v"); c.push_back(s.valueJson());
            break;
        case Sample::ENUM:
            c.push_back("k"); c.push_back("enum");
            c.push_back("v"); c.push_back(s.valueJson());
            break;
        default:
            c.push_back("k"); c.push_back("none");
        }
        if(s.hasAlarm)
        {
            c.push_back("sev"); c.push_back(std::to_string(s.severity));
            c.push_back("stat"); c.push_back(std::to_string(s.status));
            c.push_back("msg"); c.push_back(s.message);
        }
        if(!s.typeId.empty()) { c.push_back("type"); c.push_back(s.typeId); }
        if(!s.structureJson.empty()) { c.push_back("st"); c.push_back(s.structureJson); }
        if(!s.waveformRefJson.empty()) { c.push_back("ref"); c.push_back(s.waveformRefJson); }
        c.push_back("rcv"); c.push_back(std::to_string(s.receivedMs));
        c.push_back("ts"); c.push_back(s.iocTime ? "ioc" : "received");
        return c;
    }

    /** @brief [id, [field, value, ...]] -> Sample. */
    static bool entryToSample(const std::string& pv, const RespReply& entry, Sample& s, StreamId& id)
    {
        if(entry.type != RespReply::ARRAY || entry.items.size() != 2)
            return false;
        StreamId::parse(entry.items[0].text, id);
        const std::vector<RespReply>& f = entry.items[1].items;
        s = Sample();
        s.pv = pv;
        std::string kind, value, wf;
        bool haveTime = false;
        for(std::size_t i = 0; i + 1 < f.size(); i += 2)
        {
            const std::string& k = f[i].text;
            const std::string& v = f[i + 1].text;
            if(k == "t") { s.time = std::strtoll(v.c_str(), 0, 10); haveTime = true; }
            else if(k == "ev") s.event = v;
            else if(k == "acq") s.acquisition = v;
            else if(k == "p") s.protocol = v;
            else if(k == "a") s.archiver = v;
            else if(k == "k") kind = v;
            else if(k == "v") value = v;
            else if(k == "wf") wf = v;
            else if(k == "sev") { s.hasAlarm = true; s.severity = std::atoi(v.c_str()); }
            else if(k == "stat") s.status = std::atoi(v.c_str());
            else if(k == "msg") s.message = v;
            else if(k == "type") s.typeId = v;
            else if(k == "st") s.structureJson = v;
            else if(k == "ref") s.waveformRefJson = v;
            else if(k == "rcv") s.receivedMs = std::strtoll(v.c_str(), 0, 10);
            else if(k == "ts") s.iocTime = v == "ioc";
        }
        if(!haveTime)
            s.time = static_cast<TimeNs>(id.ms) * 1000000;
        if(kind == "num")
        {
            s.kind = Sample::NUMBER;
            s.numbers.assign(1, value == "NaN" ? std::numeric_limits<double>::quiet_NaN()
                                : value == "Infinity" ? std::numeric_limits<double>::infinity()
                                : value == "-Infinity" ? -std::numeric_limits<double>::infinity()
                                : std::strtod(value.c_str(), 0));
        }
        else if(kind == "arr")
        {
            s.kind = Sample::NUMBER;
            s.array = true;
            unpackDoubles(wf, s.numbers);
        }
        else if(kind == "str" || kind == "enum")
        {
            std::string err;
            if(!s.setValueJson(value, err))
                return false;
        }
        return true;
    }

    StoreConfig config_;
    Uri uri_;
    std::string password_;
    RespClient client_;
    std::map<std::string, StreamId> lastIds_;   ///< last entry written per PV (this connection)
};

} // namespace

/**
 * @brief Create a Redis store.
 *
 * @return null with `error`
 */
std::unique_ptr<IArchiveStore> createRedisStore(const StoreConfig& config, std::string& error)
{
    const std::string text = config.uri.empty() ? std::string("redis://localhost:6379/0") : config.uri;
    Uri uri;
    if(!parseUri(text, uri, error))
        return std::unique_ptr<IArchiveStore>();
    if(uri.scheme != "redis")
    {
        error = "redis: storage.uri must start with redis:// (rediss:// TLS is not supported)";
        return std::unique_ptr<IArchiveStore>();
    }
    if(config.prefix.empty() || config.prefix.find(' ') != std::string::npos)
    {
        error = "redis: storage.prefix must be non-empty without spaces";
        return std::unique_ptr<IArchiveStore>();
    }
    StoreConfig c = config;
    if(c.timeoutSeconds <= 0)
        c.timeoutSeconds = 10.0;
    return std::unique_ptr<IArchiveStore>(new RedisStore(c, uri));
}

} // namespace db
} // namespace paras
