// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ArchiverMongoTest.cpp
 * @brief PARAS archiver against a real MongoDB (needs the C++ driver).
 *
 *     PARAS_TEST_MONGO_URI=mongodb://localhost:27017 ArchiverMongoTest
 *
 * Started by tests/archiver_mongo_test.py with a PARAS CA+PVA server
 * (tests/db/ca_e2e.db, tests/db/group_llrf.db). Uses the database
 * paras_archiver_test and a collection of its own, dropped at the end.
 */
#include "Archiver.h"

#include <bsoncxx/json.hpp>
#include <mongocxx/client.hpp>
#include <mongocxx/config/version.hpp>
#include <mongocxx/exception/exception.hpp>
#include <mongocxx/instance.hpp>
#include <mongocxx/uri.hpp>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>
#include <thread>
#include <unistd.h>

using namespace paras;
using namespace paras::archiver;

static int failures = 0;
#define CHECK(cond) do { if(!(cond)) { ++failures; \
    std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); std::fflush(stdout); } } while(0)

/** @brief Poll `condition` until true or `seconds` pass. */
template<typename F>
static bool waitFor(F condition, double seconds)
{
    const auto end = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
    while(std::chrono::steady_clock::now() < end)
    {
        if(condition())
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return condition();
}

/**
 * @brief Put `v` and wait for the answer.
 *
 * @return true on success
 */
static bool putNow(const std::shared_ptr<client::Channel>& ch, const client::Value& v)
{
    std::mutex m;
    bool done = false, ok = false;
    if(!ch->put(v, [&](const client::Status& s) { std::lock_guard<std::mutex> l(m); ok = s.ok; done = true; }))
        return false;
    waitFor([&]() { std::lock_guard<std::mutex> l(m); return done; }, 3.0);
    std::lock_guard<std::mutex> l(m);
    return ok;
}

int main()
{
    const char* env = std::getenv("PARAS_TEST_MONGO_URI");
    const std::string uri = env ? env : "mongodb://localhost:27017";
    const std::string database = "paras_archiver_test";
    const std::string collection = "archiver_test_" + std::to_string(::getpid()) + "_" +
                                   std::to_string(static_cast<long long>(std::time(0)));
    std::printf("mongocxx %s, MongoDB %s, %s.%s\n", MONGOCXX_VERSION_STRING, uri.c_str(), database.c_str(),
                collection.c_str());
    std::fflush(stdout);

    StorageConfig sc;
    sc.uri = uri;
    sc.database = database;
    sc.collection = collection;
    std::string error;
    std::unique_ptr<Storage> storage = makeMongoStorage(sc, error);
    CHECK(storage);
    if(!storage)
    {
        std::printf("cannot create the MongoDB storage: %s\n", error.c_str());
        return 1;
    }
    std::printf("storage: %s\n", storage->describe().c_str());

    mongocxx::client reader{mongocxx::uri{uri}};
    mongocxx::collection coll = reader[database][collection];
    const auto count = [&](const std::string& filter) -> long long
    {
        try { return static_cast<long long>(coll.count_documents(bsoncxx::from_json(filter))); }
        catch(const std::exception& e) { std::printf("count failed: %s\n", e.what()); return -1; }
    };

    // ---- the storage writes; documents come back with BSON dates -------------------
    Config config;
    config.name = "mongo-test";
    PVConfig pv;
    pv.name = "TEST:PV";
    pv.protocol = "pva";
    std::vector<std::string> docs;
    const double now = static_cast<double>(std::time(0));
    for(int i = 0; i < 3; ++i)
    {
        client::Data d;
        d.value = client::Value(1.5 + i);
        d.time.secondsPastEpoch = static_cast<int64_t>(now) - 10 + i;
        d.time.nanoseconds = 123456789;
        docs.push_back(makeDocument(config, pv, "value", &d, now));
    }
    CHECK(storage->write(docs, error));
    if(!error.empty())
        std::printf("write error: %s\n", error.c_str());
    CHECK(count("{\"meta.pv\": \"TEST:PV\"}") == 3);
    /* A real BSON date: comparisons match only values of the same type, so t >= 1970-01-01
     * finds dates and nothing else. ("$type" cannot be used: bsoncxx::from_json reads
     * it as the legacy extended-JSON form of binary data.) */
    CHECK(count("{\"meta.pv\": \"TEST:PV\", \"t\": {\"$gte\": {\"$date\": {\"$numberLong\": \"0\"}}}}") == 3);
    CHECK(count("{\"meta.pv\": \"TEST:PV\", \"value\": 2.5, \"nsec\": 123456789}") == 1);

    // ---- the collection: time-series on MongoDB 5.0 or newer -----------------------
    try
    {
        const std::string info = bsoncxx::to_json(reader[database].run_command(bsoncxx::from_json(
            "{\"listCollections\": 1, \"filter\": {\"name\": \"" + collection + "\"}}")).view());
        const bool ts = info.find("\"timeseries\"") != std::string::npos;
        std::printf("collection type: %s\n", ts ? "time-series" : "ordinary (server without time-series collections)");
    }
    catch(const std::exception& e)
    {
        std::printf("listCollections failed: %s\n", e.what());
    }

    // ---- live: a PARAS IOC over CA and PVA into MongoDB -----------------------------
    Config live;
    CHECK(parseConfig("{\"name\": \"mongo-test\", \"storage\": {\"type\": \"mongodb\", \"uri\": \"" + uri +
                      "\", \"database\": \"" + database + "\", \"collection\": \"" + collection +
                      "\", \"spool_directory\": \"/tmp/paras-archiver-mongo-test-spool\", \"flush_seconds\": 0.2},"
                      " \"pvs\": [\"XP:AO\", {\"name\": \"XP:AO\", \"protocol\": \"ca\"}, \"LLRF:CAV1\", \"MBB:MBBO\"]}",
                      live, error));
    std::unique_ptr<Storage> liveStorage = makeMongoStorage(live.storage, error);
    CHECK(liveStorage);
    if(liveStorage)
    {
        Archiver archiver(live, std::move(liveStorage));
        archiver.start();
        CHECK(waitFor([&]() { return archiver.statistics().connected == 4; }, 8.0));
        client::Context ctx;
        auto ao = ctx.channel("pva://XP:AO");
        auto fpwr = ctx.channel("pva://LLRF:CAV1:FPWR");
        auto mbbo = ctx.channel("ca://MBB:MBBO");
        CHECK(waitFor([&]() { return ao->connected() && fpwr->connected() && mbbo->connected(); }, 5.0));
        CHECK(putNow(ao, client::Value(321.0)));
        CHECK(putNow(fpwr, client::Value(42.0)));
        CHECK(putNow(mbbo, client::Value("High")));
        std::this_thread::sleep_for(std::chrono::milliseconds(800));
        archiver.stop();
        ctx.close();
        const Statistics st = archiver.statistics();
        std::printf("live archive: stored %llu, spooled %llu, dropped %llu%s%s\n", (unsigned long long)st.stored,
                    (unsigned long long)st.spooled, (unsigned long long)st.dropped,
                    st.lastError.empty() ? "" : ", last error: ", st.lastError.c_str());
        CHECK(st.spooled == 0 && st.dropped == 0);
        CHECK(count("{\"meta.pv\": \"XP:AO\", \"meta.protocol\": \"pva\", \"value\": 321}") == 1);
        CHECK(count("{\"meta.pv\": \"XP:AO\", \"meta.protocol\": \"ca\", \"value\": 321}") == 1);
        CHECK(count("{\"meta.pv\": \"LLRF:CAV1\", \"structure.measurement.FPWR\": 42}") >= 1);
        CHECK(count("{\"meta.pv\": \"MBB:MBBO\", \"value.choice\": \"High\", \"severity\": 1}") == 1);
        CHECK(count("{\"event\": \"connected\"}") == 4);
    }

    // ---- an unreachable server fails fast, with a message ------------------------------
    StorageConfig dead = sc;
    dead.uri = "mongodb://127.0.0.1:1/?serverSelectionTimeoutMS=1500&connectTimeoutMS=1000";
    std::unique_ptr<Storage> deadStorage = makeMongoStorage(dead, error);
    CHECK(deadStorage);
    if(deadStorage)
    {
        const auto t0 = std::chrono::steady_clock::now();
        std::string deadError;
        CHECK(!deadStorage->write(docs, deadError));
        const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        std::printf("unreachable server: refused in %.1f s (%s)\n", took, deadError.c_str());
        CHECK(took < 10.0 && !deadError.empty());
    }

    try { coll.drop(); } catch(const std::exception&) {}

    if(failures == 0)
        std::printf("ArchiverMongoTest: PASS (driver, BSON dates, collection, live CA and PVA archive, group PV, enum, "
                    "unreachable server)\n");
    else
        std::printf("ArchiverMongoTest: FAIL (%d)\n", failures);
    return failures == 0 ? 0 : 1;
}
