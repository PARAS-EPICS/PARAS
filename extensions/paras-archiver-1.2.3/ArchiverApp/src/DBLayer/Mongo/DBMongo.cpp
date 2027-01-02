// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file DBMongo.cpp
 * @brief DBLayer backend "mongodb": MongoDB 5 or newer through the C++ driver
 *        (mongocxx 3.6 or newer).
 *
 * Built when the driver is found (pkg-config libmongocxx, or
 * ARCHIVER_MONGO_PREFIX); otherwise createMongoStore() reports that the build
 * has no driver.
 *
 * Writing is what Archiver/MongoStorage.cpp did before the DBLayer: the
 * archive documents go in unchanged (extended JSON -> BSON), one unordered
 * insert_many per batch, into a time-series collection (timeField "t",
 * metaField "meta", granularity "seconds") created on first use; a server
 * without time-series collections gets an ordinary one. Waveforms are BSON
 * arrays of doubles in "value".
 *
 *   \<collection>             archive documents
 *   \<collection>_snapshots   MASAR snapshots ({_id: id, ..., values: [documents]})
 *
 * Reads use find() on meta.pv and t (index the collection on {"meta.pv": 1,
 * "t": 1} if it is not a time-series collection) and the "distinct" command
 * for the PV list. Results are read back through relaxed extended JSON, so
 * they decode exactly as the archiver's own documents.
 */
#include "DBLayer.h"
#include "DBJson.h"
#include "Json.h"

#ifdef PARAS_WITH_MONGO

#include <bsoncxx/builder/basic/document.hpp>
#include <bsoncxx/builder/basic/kvp.hpp>
#include <bsoncxx/exception/exception.hpp>
#include <bsoncxx/json.hpp>
#include <mongocxx/client.hpp>
#include <mongocxx/config/version.hpp>
#include <mongocxx/exception/exception.hpp>
#include <mongocxx/instance.hpp>
#include <mongocxx/options/find.hpp>
#include <mongocxx/options/insert.hpp>
#include <mongocxx/uri.hpp>

#include <algorithm>

namespace paras {
namespace db {

namespace {

/**
 * @brief The MongoDB C++ driver needs exactly one mongocxx::instance per
 *        process, created before any client: a function-local static gives
 *        that.
 */
mongocxx::instance& driver()
{
    static mongocxx::instance instance{};    // once per process
    return instance;
}

/** @brief An Extended JSON date of `ms`. */
std::string dateJson(int64_t ms)
{
    return "{\"$date\":{\"$numberLong\":\"" + std::to_string(ms) + "\"}}";
}

/** @brief `t` in ms, rounded down (also for negative times). */
int64_t floorMs(TimeNs t)
{
    int64_t q = t / 1000000;
    if(t % 1000000 != 0 && t < 0)
        --q;
    return q;
}

/** @brief A BSON document as relaxed Extended JSON. */
std::string relaxed(bsoncxx::document::view v)
{
    return bsoncxx::to_json(v, bsoncxx::ExtendedJsonMode::k_relaxed);
}

/**
 * @brief The MongoDB store: one document per sample in a collection, snapshots
 *        in their own collection.
 */
class MongoStore : public IArchiveStore
{
public:
    /** @brief A store for `c` on the server `uri` (connects on first use). */
    MongoStore(const StoreConfig& c, const mongocxx::uri& uri)
        : config_(c), client_(uri), prepared_(false), skipped_(0) {}

    std::string describe() const override
    {
        return "MongoDB " + config_.uri + " " + config_.database + "." + config_.collection +
               " (mongocxx " MONGOCXX_VERSION_STRING ")";
    }

    bool write(const std::vector<Sample>& batch, std::string& error) override
    {
        std::vector<std::string> docs;
        docs.reserve(batch.size());
        for(std::size_t i = 0; i < batch.size(); ++i)
            docs.push_back(encodeDocument(batch[i]));
        return writeDocuments(docs, error);
    }

    /**
     * @brief The archive documents are already MongoDB extended JSON: they are
     *        parsed into BSON and inserted as they are (insert_many, one round
     *        trip).
     */
    bool writeDocuments(const std::vector<std::string>& documents, std::string& error) override
    {
        std::vector<bsoncxx::document::value> docs;
        docs.reserve(documents.size());
        for(std::size_t i = 0; i < documents.size(); ++i)
        {
            try
            {
                docs.push_back(bsoncxx::from_json(documents[i]));
            }
            catch(const bsoncxx::exception&)
            {
                ++skipped_;                    // not a valid document: never storable
            }
        }
        if(docs.empty())
            return true;
        return guarded(error, [&]() {
            if(!prepared_)
                prepare();
            mongocxx::options::insert options;
            options.ordered(false);
            auto result = client_[config_.database][config_.collection].insert_many(docs, options);
            if(!result || static_cast<std::size_t>(result->inserted_count()) != docs.size())
            {
                error = "MongoDB stored only part of a batch";
                return false;
            }
            return true;
        });
    }

    bool listPVs(std::vector<std::string>& pvs, std::string& error) override
    {
        pvs.clear();
        return guarded(error, [&]() {
            using bsoncxx::builder::basic::kvp;
            using bsoncxx::builder::basic::make_document;
            bsoncxx::document::value reply = client_[config_.database].run_command(
                make_document(kvp("distinct", config_.collection), kvp("key", "meta.pv")));
            JsonValue root;
            std::string err;
            if(!parseJson(relaxed(reply.view()), root, err))
            {
                error = "MongoDB distinct: " + err;
                return false;
            }
            if(const JsonValue* values = root.get("values"))
                for(std::size_t i = 0; i < values->items.size(); ++i)
                    if(values->items[i].type == JsonValue::STRING)
                        pvs.push_back(values->items[i].text);
            std::sort(pvs.begin(), pvs.end());
            return true;
        });
    }

    bool history(const HistoryQuery& q, std::vector<Sample>& out, std::string& error) override
    {
        out.clear();
        std::string filter = "{\"meta.pv\":";
        jsonQuote(filter, q.pv);
        std::string range;
        if(q.start != kTimeMin)
            range += "\"$gte\":" + dateJson(floorMs(q.start));
        if(q.end != kTimeMax)
            range += std::string(range.empty() ? "" : ",") + "\"$lte\":" + dateJson(floorMs(q.end));
        if(!range.empty())
            filter += ",\"t\":{" + range + "}";
        if(q.valuesOnly)
            filter += ",\"event\":\"value\"";
        filter += '}';
        const std::size_t want = q.limit > 0 ? q.limit + q.limit / 8 + 8 : 0;
        if(!find(filter, "{\"t\":1,\"nsec\":1}", want, out, error))
            return false;
        std::vector<Sample> kept;
        for(std::size_t i = 0; i < out.size(); ++i)
            if(out[i].time >= q.start && out[i].time <= q.end)
                kept.push_back(out[i]);
        out.swap(kept);
        std::stable_sort(out.begin(), out.end(), [](const Sample& a, const Sample& b) { return a.time < b.time; });
        removeDuplicates(out);
        if(q.limit > 0 && out.size() > q.limit)
            out.resize(q.limit);
        return true;
    }

    bool latest(const std::string& pv, TimeNs at, Sample& out, bool& found, std::string& error) override
    {
        found = false;
        std::string filter = "{\"meta.pv\":";
        jsonQuote(filter, pv);
        filter += ",\"event\":\"value\",\"t\":{\"$lte\":" + dateJson(floorMs(at)) + "}}";
        std::vector<Sample> samples;
        /* A few, in case some in the last millisecond are after `at`. */
        if(!find(filter, "{\"t\":-1,\"nsec\":-1}", 8, samples, error))
            return false;
        for(std::size_t i = 0; i < samples.size(); ++i)
            if(samples[i].time <= at && (!found || samples[i].time > out.time))
            {
                out = samples[i];
                found = true;
            }
        return true;
    }

    bool saveSnapshot(const Snapshot& snapIn, std::string& id, std::string& error) override
    {
        Snapshot snap = snapIn;
        if(snap.info.id.empty())
            snap.info.id = newSnapshotId(snap.info.created);
        std::string json = encodeSnapshot(snap);
        std::string idField = "{\"_id\":";
        jsonQuote(idField, snap.info.id);
        idField += ',';
        json.replace(0, 1, idField);
        return guarded(error, [&]() {
            client_[config_.database][config_.collection + "_snapshots"].insert_one(bsoncxx::from_json(json));
            id = snap.info.id;
            return true;
        });
    }

    bool listSnapshots(const std::string& name, std::vector<SnapshotInfo>& out, std::string& error) override
    {
        out.clear();
        std::string filter = "{}";
        if(!name.empty())
        {
            filter = "{\"name\":";
            jsonQuote(filter, name);
            filter += '}';
        }
        return guarded(error, [&]() {
            mongocxx::options::find options;
            options.sort(bsoncxx::from_json("{\"created_ns\":-1}"));
            options.projection(bsoncxx::from_json("{\"values\":0}"));
            mongocxx::cursor cursor =
                client_[config_.database][config_.collection + "_snapshots"].find(bsoncxx::from_json(filter), options);
            for(auto it = cursor.begin(); it != cursor.end(); ++it)
            {
                Snapshot snap;
                std::string err;
                if(decodeSnapshot(relaxed(*it), snap, err))
                    out.push_back(snap.info);   // count: the stored field (values are not fetched)
            }
            return true;
        });
    }

    bool loadSnapshot(const std::string& id, Snapshot& out, bool& found, std::string& error) override
    {
        found = false;
        std::string filter = "{\"_id\":";
        jsonQuote(filter, id);
        filter += '}';
        return guarded(error, [&]() {
            mongocxx::options::find options;
            options.limit(1);
            mongocxx::cursor cursor =
                client_[config_.database][config_.collection + "_snapshots"].find(bsoncxx::from_json(filter), options);
            for(auto it = cursor.begin(); it != cursor.end(); ++it)
            {
                if(!decodeSnapshot(relaxed(*it), out, error))
                    return false;
                found = true;
                break;
            }
            return true;
        });
    }

private:
    /**
     * @brief Runs a driver call and turns any exception into a false return
     *        with the message, so the archiver's writer sees an ordinary
     *        failure (and spools) instead of an exception ending the thread.
     */
    template<class F> bool guarded(std::string& error, F f)
    {
        try
        {
            return f();
        }
        catch(const mongocxx::exception& e)
        {
            error = std::string("MongoDB: ") + e.what();
        }
        catch(const bsoncxx::exception& e)
        {
            error = std::string("MongoDB (BSON): ") + e.what();
        }
        catch(const std::exception& e)
        {
            error = std::string("MongoDB: ") + e.what();
        }
        return false;
    }

    /**
     * @brief Run a find with `filter`, `sort` and `limit` and decode the
     *        documents.
     *
     * @return false with `error`
     */
    bool find(const std::string& filter, const std::string& sort, std::size_t limit, std::vector<Sample>& out,
              std::string& error)
    {
        return guarded(error, [&]() {
            mongocxx::options::find options;
            options.sort(bsoncxx::from_json(sort));
            if(limit > 0)
                options.limit(static_cast<std::int64_t>(limit));
            mongocxx::cursor cursor =
                client_[config_.database][config_.collection].find(bsoncxx::from_json(filter), options);
            for(auto it = cursor.begin(); it != cursor.end(); ++it)
            {
                Sample s;
                std::string err;
                if(decodeDocument(relaxed(*it), s, err))
                    out.push_back(s);
            }
            return true;
        });
    }

    /**
     * @brief On first use, create the collection as a time-series collection
     *        (time field "t", meta field "meta"), which MongoDB stores
     *        compressed by time.
     */
    void prepare()
    {
        using bsoncxx::builder::basic::kvp;
        using bsoncxx::builder::basic::make_document;
        mongocxx::database db = client_[config_.database];
        if(!db.has_collection(config_.collection))
        {
            try
            {
                db.run_command(make_document(
                    kvp("create", config_.collection),
                    kvp("timeseries", make_document(kvp("timeField", "t"), kvp("metaField", "meta"),
                                                    kvp("granularity", "seconds")))));
            }
            catch(const mongocxx::exception&)
            {
                /* Created meanwhile by someone else, or a server without
                 * time-series collections (before 5.0): the first insert
                 * creates an ordinary collection. A server that cannot be
                 * reached fails the insert as well, and the batch is spooled. */
            }
        }
        prepared_ = true;
    }

    StoreConfig config_;
    mongocxx::client client_;
    bool prepared_;
    uint64_t skipped_;
};

} // namespace

/**
 * @brief Create a MongoDB store (default URI mongodb://localhost).
 *
 * @return null with `error`
 */
std::unique_ptr<IArchiveStore> createMongoStore(const StoreConfig& config, std::string& error)
{
    StoreConfig c = config;
    if(c.uri.empty())
        c.uri = "mongodb://localhost:27017";
    try
    {
        driver();
        mongocxx::uri uri(c.uri);
        return std::unique_ptr<IArchiveStore>(new MongoStore(c, uri));
    }
    catch(const mongocxx::exception& e)
    {
        error = std::string("MongoDB URI ") + c.uri + ": " + e.what();
        return std::unique_ptr<IArchiveStore>();
    }
}

} // namespace db
} // namespace paras

#else

namespace paras {
namespace db {

/**
 * @brief This build has no MongoDB driver: always fails with an explanation.
 */
std::unique_ptr<IArchiveStore> createMongoStore(const StoreConfig&, std::string& error)
{
    error = "this program was built without the MongoDB C++ driver (mongocxx); "
            "install it and rebuild (make archiver-info), or use another storage type";
    return std::unique_ptr<IArchiveStore>();
}

} // namespace db
} // namespace paras

#endif
