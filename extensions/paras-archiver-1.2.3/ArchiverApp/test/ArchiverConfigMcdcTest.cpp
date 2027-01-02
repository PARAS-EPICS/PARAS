// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ArchiverConfigMcdcTest.cpp
 * @brief ArchiverConfigMcdcTest: the archiver's configuration checks
 *        (Archiver::parseConfig) with one input per condition, for MC/DC: each
 *        key of the wrong type, each enumerated value and its neighbours, each
 *        limit at and beyond its bound, duplicates, the file storage writing
 *        into a new directory tree.
 */
#include "Archiver.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

using namespace paras::archiver;
namespace db = paras::db;

static int g_checks = 0, g_failures = 0;
#define CHECK(cond) do { ++g_checks; if(!(cond)) { ++g_failures; \
    std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while(0)

/** @brief True when the configuration `text` is accepted. */
static bool ok(const std::string& text)
{
    Config c;
    std::string e;
    return parseConfig(text, c, e);
}

/** @brief A configuration with the PV entry `pv`. */
static std::string withPv(const std::string& pv) { return "{\"pvs\": [" + pv + "]}"; }
/** @brief A configuration with the storage members `st` and one PV. */
static std::string withStorage(const std::string& st) { return "{\"storage\": {" + st + "}, \"pvs\": [\"A\"]}"; }

int main()
{
    /* Top level. */
    CHECK(ok("{\"pvs\": [\"A\"]}"));
    CHECK(!ok("not json {") && !ok("[1]") && !ok("{}") && !ok("{\"pvs\": []}") && !ok("{\"pvs\": \"A\"}"));
    CHECK(!ok("{\"name\": 5, \"pvs\": [\"A\"]}") && !ok("{\"default_protocol\": 1, \"pvs\": [\"A\"]}"));
    CHECK(ok("{\"name\": \"n\", \"default_protocol\": \"ca\", \"pvs\": [\"A\"]}"));
    CHECK(ok("{\"default_protocol\": \"pva\", \"pvs\": [\"A\"]}") && !ok("{\"default_protocol\": \"http\", \"pvs\": [\"A\"]}"));
    /* Monitor queue asked of the IOC: default 8, per-PV override, 0 = server default. */
    {
        Config c; std::string e;
        CHECK(parseConfig("{\"pvs\": [\"A\", {\"name\": \"B\", \"queue_size\": 2}, {\"name\": \"C\", \"queue_size\": 0}]}", c, e));
        CHECK(c.defaultQueueSize == 8 && c.pvs.size() == 3 && c.pvs[0].queueSize == 8 &&
              c.pvs[1].queueSize == 2 && c.pvs[2].queueSize == 0);
        CHECK(parseConfig("{\"default_queue_size\": 32, \"pvs\": [\"A\"]}", c, e) && c.pvs[0].queueSize == 32);
    }
    CHECK(ok("{\"default_queue_size\": 0, \"pvs\": [\"A\"]}") && ok("{\"default_queue_size\": 1000, \"pvs\": [\"A\"]}"));
    CHECK(!ok("{\"default_queue_size\": -1, \"pvs\": [\"A\"]}") && !ok("{\"default_queue_size\": 1001, \"pvs\": [\"A\"]}") &&
          !ok("{\"default_queue_size\": 2.5, \"pvs\": [\"A\"]}") && !ok("{\"default_queue_size\": \"8\", \"pvs\": [\"A\"]}"));
    CHECK(ok(withPv("{\"name\": \"A\", \"queue_size\": 1000}")));
    CHECK(!ok(withPv("{\"name\": \"A\", \"queue_size\": -1}")) && !ok(withPv("{\"name\": \"A\", \"queue_size\": 1001}")) &&
          !ok(withPv("{\"name\": \"A\", \"queue_size\": 1.5}")) && !ok(withPv("{\"name\": \"A\", \"queue_size\": true}")));
    /* Storage. */
    CHECK(!ok("{\"storage\": 3, \"pvs\": [\"A\"]}"));
    for(const char* t : { "mongodb", "files", "hybrid" })
        CHECK(ok(withStorage(std::string("\"type\": \"") + t + "\"")));
    CHECK(!ok(withStorage("\"type\": \"sql\"")) && !ok(withStorage("\"type\": 1")));
    for(const char* key : { "uri", "waveform_file", "database", "collection", "directory", "spool_directory" })
        CHECK(!ok(withStorage(std::string("\"") + key + "\": 7")) && ok(withStorage(std::string("\"") + key + "\": \"x\"")));
    for(const char* key : { "max_spool_mb", "batch_size", "flush_seconds", "max_queue" })
    {
        CHECK(ok(withStorage(std::string("\"") + key + "\": 5")));
        CHECK(!ok(withStorage(std::string("\"") + key + "\": 0")));
        CHECK(!ok(withStorage(std::string("\"") + key + "\": \"5\"")));
    }
    CHECK(!ok(withStorage("\"batch_size\": 0.5")) && !ok(withStorage("\"max_queue\": -1")));
    CHECK(ok(withStorage("\"waveform_references\": true")) && !ok(withStorage("\"waveform_references\": 1")));
    /* DBLayer storage keys (4.13). */
    for(const char* t : { "postgresql", "postgres", "redis" })
        CHECK(ok(withStorage(std::string("\"type\": \"") + t + "\"")));
    {
        Config c;
        std::string e;
        CHECK(parseConfig(withStorage("\"type\": \"postgres\", \"table\": \"arch.samples\""), c, e) &&
              c.storage.type == "postgresql" && c.storage.collection == "arch.samples");
        CHECK(parseConfig(withStorage("\"type\": \"hybrid\", \"metadata\": \"postgres\""), c, e) &&
              c.storage.metadata == "postgresql");
        CHECK(parseConfig(withStorage("\"type\": \"redis\", \"prefix\": \"lin\", \"max_length\": 1000"), c, e) &&
              c.storage.prefix == "lin" && c.storage.maxLength == 1000);
        db::StoreConfig sc = storeConfig(c.storage, "redis");
        CHECK(sc.type == "redis" && sc.prefix == "lin" && sc.maxLength == 1000);
        CHECK(!parseConfig(withStorage("\"type\": \"sqlite\""), c, e) && e.find("postgresql") != std::string::npos);
        StorageConfig defaults;
        CHECK(defaults.metadata == "mongodb" && defaults.prefix == "paras" && defaults.timeoutSeconds == 10.0);
    }
    for(const char* m : { "mongodb", "files", "postgresql", "redis" })
        CHECK(ok(withStorage(std::string("\"metadata\": \"") + m + "\"")));
    CHECK(!ok(withStorage("\"metadata\": \"hybrid\"")) && !ok(withStorage("\"metadata\": 2")));
    for(const char* key : { "password", "table", "prefix" })
        CHECK(!ok(withStorage(std::string("\"") + key + "\": 7")) && ok(withStorage(std::string("\"") + key + "\": \"x\"")));
    CHECK(ok(withStorage("\"timeout_seconds\": 0.5")) && !ok(withStorage("\"timeout_seconds\": 0")) &&
          !ok(withStorage("\"timeout_seconds\": \"5\"")));
    CHECK(ok(withStorage("\"max_length\": 0")) && !ok(withStorage("\"max_length\": -1")));
    CHECK(ok(withStorage("\"timescale\": true")) && !ok(withStorage("\"timescale\": \"yes\"")));
    /* chunks storage: stages, catalog, runs, mover (4.14). */
    {
        Config c;
        std::string e;
        CHECK(parseConfig(withStorage("\"type\": \"chunks\", \"stages\": [{\"name\": \"sts\", \"directory\": \"/s\", "
                                      "\"partition\": \"hour\"}, {\"directory\": \"/m\", \"partition\": \"day\", "
                                      "\"retention_days\": 7}], \"runs_directory\": \"/r\", \"move_grace_seconds\": 30, "
                                      "\"fsync\": true, \"catalog\": \"/c\""), c, e) &&
              c.storage.stages.size() == 2 && c.storage.stages[1].retentionDays == 7 &&
              c.storage.stages[0].partition == "hour" && c.storage.runsDirectory == "/r" &&
              c.storage.moveGraceSeconds == 30 && c.storage.fsync && c.storage.catalog == "/c");
        db::StoreConfig sc = storeConfig(c.storage, "chunks");
        CHECK(sc.stages.size() == 2 && sc.stages[0].directory == "/s" && sc.moveGraceSeconds == 30 && sc.fsync);
    }
    CHECK(ok(withStorage("\"type\": \"chunks\"")) && ok(withStorage("\"stages\": [{\"directory\": \"d\"}]")));
    CHECK(!ok(withStorage("\"stages\": []")) && !ok(withStorage("\"stages\": {}")) && !ok(withStorage("\"stages\": [1]")));
    CHECK(!ok(withStorage("\"stages\": [{\"partition\": \"day\"}]")) &&
          !ok(withStorage("\"stages\": [{\"directory\": \"d\", \"partition\": \"week\"}]")) &&
          !ok(withStorage("\"stages\": [{\"directory\": \"d\", \"retention_days\": -1}]")) &&
          !ok(withStorage("\"stages\": [{\"directory\": 3}]")));
    for(const char* part : { "hour", "day", "month", "none" })
        CHECK(ok(withStorage(std::string("\"stages\": [{\"directory\": \"d\", \"partition\": \"") + part + "\"}]")));
    CHECK(!ok(withStorage("\"move_grace_seconds\": -1")) && ok(withStorage("\"move_grace_seconds\": 0")) &&
          !ok(withStorage("\"fsync\": 1")) && !ok(withStorage("\"runs_directory\": 1")) && !ok(withStorage("\"catalog\": 1")));
    /* masar section (4.13); groups with system and description (4.14). */
    {
        Config c;
        std::string e;
        CHECK(parseConfig("{\"masar\": {\"groups\": {\"RFQ\": {\"system\": \"LEHIPA\", \"description\": \"rf\", "
                          "\"pvs\": [\"A\"]}}}, \"pvs\": [\"A\"]}", c, e) &&
              c.groupInfo["RFQ"].first == "LEHIPA" && c.groupInfo["RFQ"].second == "rf" && c.groups["RFQ"].size() == 1);
    }
    CHECK(!ok("{\"masar\": {\"groups\": {\"G\": {\"system\": \"S\"}}}, \"pvs\": [\"A\"]}") &&
          !ok("{\"masar\": {\"groups\": {\"G\": {\"system\": 1, \"pvs\": [\"A\"]}}}, \"pvs\": [\"A\"]}") &&
          !ok("{\"masar\": {\"groups\": {\"G\": {\"description\": 1, \"pvs\": [\"A\"]}}}, \"pvs\": [\"A\"]}"));
    {
        Config c;
        std::string e;
        CHECK(parseConfig("{\"pvs\": [\"A\", \"B\"]}", c, e) && c.masarService == "PARAS:ARCHIVE" &&
              c.groups.size() == 1 && c.groups["all"].size() == 2);
        CHECK(parseConfig("{\"masar\": {\"service\": \"S\", \"groups\": {\"G\": [\"X\", \"Y\"]}}, \"pvs\": [\"A\"]}", c, e) &&
              c.masarService == "S" && c.groups.size() == 1 && c.groups["G"].size() == 2);
    }
    CHECK(!ok("{\"masar\": 1, \"pvs\": [\"A\"]}") && !ok("{\"masar\": {\"service\": \"\"}, \"pvs\": [\"A\"]}"));
    CHECK(!ok("{\"masar\": {\"service\": 3}, \"pvs\": [\"A\"]}") && !ok("{\"masar\": {\"groups\": []}, \"pvs\": [\"A\"]}"));
    CHECK(!ok("{\"masar\": {\"groups\": {\"G\": []}}, \"pvs\": [\"A\"]}") &&
          !ok("{\"masar\": {\"groups\": {\"G\": [1]}}, \"pvs\": [\"A\"]}") &&
          !ok("{\"masar\": {\"groups\": {\"G\": [\"\"]}}, \"pvs\": [\"A\"]}"));
    CHECK(ok("{\"masar\": {}, \"pvs\": [\"A\"]}"));
    /* PVs. */
    CHECK(!ok(withPv("5")) && !ok(withPv("{}")) && !ok(withPv("{\"name\": \"\"}")));
    CHECK(!ok(withPv("{\"name\": 1}")) && !ok(withPv("{\"name\": \"A\", \"protocol\": 1}")));
    CHECK(!ok(withPv("{\"name\": \"A\", \"mode\": 1}")) && !ok(withPv("{\"name\": \"A\", \"period\": \"1\"}")));
    CHECK(!ok(withPv("{\"name\": \"A\", \"deadband\": \"1\"}")) && !ok(withPv("{\"name\": \"A\", \"store\": 1}")));
    CHECK(ok(withPv("{\"name\": \"A\", \"protocol\": \"ca\"}")) && !ok(withPv("{\"name\": \"A\", \"protocol\": \"udp\"}")));
    for(const char* m : { "monitor", "scan", "both" })
        CHECK(ok(withPv(std::string("{\"name\": \"A\", \"mode\": \"") + m + "\"}")));
    CHECK(!ok(withPv("{\"name\": \"A\", \"mode\": \"poll\"}")));
    CHECK(ok(withPv("{\"name\": \"A\", \"mode\": \"scan\", \"period\": 0.01}")));
    CHECK(!ok(withPv("{\"name\": \"A\", \"mode\": \"scan\", \"period\": 0.001}")));
    CHECK(!ok(withPv("{\"name\": \"A\", \"mode\": \"both\", \"period\": 0.001}")));
    CHECK(ok(withPv("{\"name\": \"A\", \"mode\": \"monitor\", \"period\": 0.001}")));   // period unused
    CHECK(ok(withPv("{\"name\": \"A\", \"deadband\": 0}")) && !ok(withPv("{\"name\": \"A\", \"deadband\": -1}")));
    for(const char* st : { "auto", "value", "structure" })
        CHECK(ok(withPv(std::string("{\"name\": \"A\", \"store\": \"") + st + "\"}")));
    CHECK(!ok(withPv("{\"name\": \"A\", \"store\": \"both\"}")));
    /* Duplicates: the same name on the same protocol; other protocol is fine. */
    CHECK(!ok(withPv("\"A\", \"A\"")));
    CHECK(ok(withPv("\"A\", {\"name\": \"A\", \"protocol\": \"ca\"}")));
    /* loadConfig on a missing file. */
    Config c;
    std::string e;
    CHECK(!loadConfig("/nonexistent/archiver.json", c, e) && !e.empty());

    /* File storage: a new nested directory, then a directory that cannot be
     * created (under a regular file). */
    char base[] = "/tmp/paras-arch-mcdc-XXXXXX";
    CHECK(::mkdtemp(base) != 0);
    std::unique_ptr<Storage> files = makeFileStorage(std::string(base) + "/a/b/c");
    CHECK(files && files->write({ "{\"x\": 1}", "{\"x\": 2}" }, e));
    const std::string blocker = std::string(base) + "/file";
    std::FILE* f = std::fopen(blocker.c_str(), "w");
    if(f) std::fclose(f);
    std::unique_ptr<Storage> blocked = makeFileStorage(blocker + "/sub");
    CHECK(blocked && !blocked->write({ "{\"x\": 3}" }, e));
    std::string cmd = std::string("rm -rf ") + base;
    CHECK(std::system(cmd.c_str()) == 0);

    /* Documents: each store mode, with and without a value, with and
     * without a structure type ID; integers and fractions. */
    Config cfg;
    PVConfig pv;
    pv.name = "A";
    pv.protocol = "pva";
    paras::client::Data withValue;
    withValue.value = paras::client::Value(2.0);
    withValue.structure = paras::client::Structure::create("epics:nt/NTScalar:1.0");
    withValue.structure.set("value", paras::client::Value(2.0));
    paras::client::Data noValue;
    noValue.structure = paras::client::Structure::create("");
    noValue.structure.set("x", paras::client::Value(1.0));
    paras::client::Data fraction;
    fraction.value = paras::client::Value(2.5);
    paras::client::Data huge;
    huge.value = paras::client::Value(1e17);
    for(const char* store : { "auto", "value", "structure" })
    {
        pv.store = store;
        const std::string a = makeDocument(cfg, pv, "value", &withValue, 1794400000.25);
        const std::string b = makeDocument(cfg, pv, "value", &noValue, 1794400000.25, "scan");
        CHECK(a.find("\"value\":2") != std::string::npos && a.find("\"type\":\"epics:nt/NTScalar:1.0\"") != std::string::npos);
        CHECK((a.find("\"structure\"") != std::string::npos) == (std::string(store) == "structure"));
        CHECK((b.find("\"structure\"") != std::string::npos) == (std::string(store) != "value"));
        CHECK(b.find("\"type\"") == std::string::npos && b.find("\"acquisition\":\"scan\"") != std::string::npos);
    }
    CHECK(makeDocument(cfg, pv, "value", &fraction, 1.0).find("2.5") != std::string::npos);
    CHECK(makeDocument(cfg, pv, "value", &huge, 1.0).find("e+17") != std::string::npos);
    CHECK(makeDocument(cfg, pv, "connected", 0, 1.0).find("\"connected\"") != std::string::npos);

    if(g_failures)
    {
        std::printf("ArchiverConfigMcdcTest: FAIL (%d of %d checks)\n", g_failures, g_checks);
        return 1;
    }
    std::printf("ArchiverConfigMcdcTest: PASS (%d checks: configuration keys, types, enumerations, limits, "
                "duplicates; DBLayer storage and masar keys; file storage directories)\n", g_checks);
    return 0;
}
