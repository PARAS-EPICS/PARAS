// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ArchiverTest.cpp
 * @brief PARAS archiver against a running PARAS CA+PVA server with
 *        tests/db/ca_e2e.db and tests/db/group_llrf.db (started by
 *        tests/archiver_test.py, which restarts it once: the test prints
 *        "RESTART" and waits for a line on stdin).
 *
 *     ArchiverTest \<scratch directory>
 */
#include "Archiver.h"
#include "Json.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <dirent.h>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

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
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return condition();
}

/** @brief Keeps documents in memory; can be made to fail. */
class MemoryStorage : public Storage
{
public:
    bool write(const std::vector<std::string>& documents, std::string& error) override
    {
        std::lock_guard<std::mutex> lock(m);
        if(fail)
        {
            error = "storage offline (test)";
            return false;
        }
        docs.insert(docs.end(), documents.begin(), documents.end());
        return true;
    }
    std::string describe() const override { return "memory"; }

    std::vector<JsonValue> parsed(const std::string& pv = std::string(), const std::string& protocol = std::string(),
                                  const std::string& event = "value")
    {
        std::lock_guard<std::mutex> lock(m);
        std::vector<JsonValue> out;
        for(const std::string& d : docs)
        {
            JsonValue v;
            std::string err;
            if(!parseJson(d, v, err))
                continue;
            const JsonValue* meta = v.get("meta");
            if(!pv.empty() && (!meta || !meta->get("pv") || meta->get("pv")->text != pv))
                continue;
            if(!protocol.empty() && (!meta || !meta->get("protocol") || meta->get("protocol")->text != protocol))
                continue;
            if(!event.empty() && (!v.get("event") || v.get("event")->text != event))
                continue;
            out.push_back(v);
        }
        return out;
    }
    /** @brief The number of documents. */
    std::size_t size() { std::lock_guard<std::mutex> lock(m); return docs.size(); }
    /** @brief A copy of the documents. */
    std::vector<std::string> raw() { std::lock_guard<std::mutex> lock(m); return docs; }

    std::mutex m;
    std::vector<std::string> docs;
    bool fail = false;
};

/** @brief True when a document has the value `v`. */
static bool hasValue(const std::vector<JsonValue>& docs, double v)
{
    for(const JsonValue& d : docs)
        if(d.get("value") && d.get("value")->type == JsonValue::NUMBER && std::fabs(d.get("value")->number - v) < 1e-9)
            return true;
    return false;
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

/** @brief The entries of a directory. */
static std::vector<std::string> listDir(const std::string& path)
{
    std::vector<std::string> out;
    if(DIR* d = opendir(path.c_str()))
    {
        while(dirent* e = readdir(d))
            if(e->d_name[0] != '.')
                out.push_back(e->d_name);
        closedir(d);
    }
    return out;
}

int main(int argc, char** argv)
{
    const std::string scratch = argc > 1 ? argv[1] : "/tmp/archiver-test";

    // ---- configuration ----------------------------------------------------------
    Config c;
    std::string err;
    CHECK(!parseConfig("{}", c, err) && err.find("pvs") != std::string::npos);
    CHECK(!parseConfig("{\"pvs\": [{\"name\": \"A\", \"protocol\": \"modbus\"}]}", c, err) && err.find("protocol") != std::string::npos);
    CHECK(!parseConfig("{\"pvs\": [\"A\", \"A\"]}", c, err) && err.find("twice") != std::string::npos);
    CHECK(!parseConfig("{\"storage\": {\"type\": \"oracle\"}, \"pvs\": [\"A\"]}", c, err) && err.find("storage.type") != std::string::npos);
    CHECK(!parseConfig("{\"pvs\": [{\"name\": \"A\", \"deadband\": -1}]}", c, err) && err.find("deadband") != std::string::npos);
    CHECK(!parseConfig("{\"pvs\": [{\"name\": \"A\", \"mode\": \"scan\", \"period\": 0}]}", c, err) && err.find("period") != std::string::npos);
    CHECK(parseConfig("{\"storage\": {\"type\": \"hybrid\", \"waveform_file\": \"/tmp/test-waveforms.h5\"}, "
                      "\"pvs\": [{\"name\": \"BPM:WAVEFORM\", \"mode\": \"both\", \"period\": 0.1}]}", c, err));
    CHECK(c.storage.type == "hybrid" && c.storage.waveformFile == "/tmp/test-waveforms.h5");
    CHECK(c.pvs.size() == 1 && c.pvs[0].mode == "both" && c.pvs[0].period == 0.1);
    client::Data waveformData;
    waveformData.value = client::Value(std::vector<double>{1.0, 2.0, 3.0});
    PVConfig waveformPV; waveformPV.name = "BPM:01:WAVEFORM"; waveformPV.protocol = "pva";
    JsonValue waveformDocument;
    CHECK(parseJson(makeDocument(c, waveformPV, "value", &waveformData, 1794400000.5, "monitor"), waveformDocument, err));
    CHECK(waveformDocument.get("value") && waveformDocument.get("value")->type == JsonValue::ARRAY &&
          waveformDocument.get("value")->items.size() == 3);
    CHECK(waveformDocument.get("acquisition") && waveformDocument.get("acquisition")->text == "monitor");
    CHECK(parseJson(makeDocument(c, waveformPV, "value", &waveformData, 1794400000.5, "scan"), waveformDocument, err));
    CHECK(waveformDocument.get("acquisition") && waveformDocument.get("acquisition")->text == "scan");
    CHECK(!parseConfig("{\"pvs\": [", c, err) && err.find("JSON") != std::string::npos);
    CHECK(parseConfig("{\"default_protocol\": \"ca\", \"pvs\": [\"A\", {\"name\": \"A\", \"protocol\": \"pva\"}]}", c, err));
    CHECK(c.pvs.size() == 2 && c.pvs[0].protocol == "ca" && c.pvs[1].protocol == "pva");   // same name, two protocols
    std::string example;
    /* The example configurations: $ARCHIVER_EXAMPLES (make test sets it), else ./config. */
    const std::string examples = std::getenv("ARCHIVER_EXAMPLES") ? std::getenv("ARCHIVER_EXAMPLES") : "config";
    {
        std::ifstream in((examples + "/archiver.example.json").c_str());
        example.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    CHECK(parseConfig(example, c, err) && c.storage.type == "mongodb" && c.pvs.size() == 8);
    {
        std::ifstream in((examples + "/archiver-hybrid.example.json").c_str());
        example.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    CHECK(parseConfig(example, c, err) && c.storage.type == "hybrid" && !c.storage.waveformReferences &&
          c.storage.waveformFile == "/var/lib/paras-archiver/waveforms.h5");
    CHECK(parseConfig("{\"storage\": {\"type\": \"hybrid\", \"waveform_references\": true}, \"pvs\": [\"A\"]}", c, err) &&
          c.storage.waveformReferences);
    CHECK(!parseConfig("{\"storage\": {\"waveform_references\": 1}, \"pvs\": [\"A\"]}", c, err) &&
          err.find("true or false") != std::string::npos);
    CHECK(!parseConfig("{\"pvs\": [{\"name\": \"A\", \"mode\": \"bogus\"}]}", c, err) &&
          err.find("\"both\"") != std::string::npos);

    // ---- live archive ------------------------------------------------------------------
    Config config;
    CHECK(parseConfig(
        "{\"name\": \"test\", \"storage\": {\"type\": \"files\", \"spool_directory\": \"" + scratch + "/spool\","
        " \"batch_size\": 50, \"flush_seconds\": 0.1},"
        " \"pvs\": [ {\"name\": \"XP:AO\", \"deadband\": 0.5},"
        "            {\"name\": \"XP:AO\", \"protocol\": \"ca\"},"
        "            \"MBB:MBBO\", \"CA:SO\", \"LLRF:CAV1\","
        "            {\"name\": \"CNV:AO\", \"mode\": \"scan\", \"period\": 0.2},"
        "            {\"name\": \"CA:ALARM\", \"mode\": \"both\", \"period\": 0.2, \"deadband\": 1000} ] }", config, err));
    MemoryStorage* memory = new MemoryStorage();
    Archiver archiver(config, std::unique_ptr<Storage>(memory));
    archiver.start();
    CHECK(waitFor([&]() { return archiver.statistics().connected == 7; }, 8.0));
    CHECK(memory->parsed("", "", "connected").size() == 7 || waitFor([&]() { return memory->parsed("", "", "connected").size() == 7; }, 2.0));

    client::Context ctx;
    auto ao = ctx.channel("pva://XP:AO");
    auto mbbo = ctx.channel("pva://MBB:MBBO");
    auto fpwr = ctx.channel("pva://LLRF:CAV1:FPWR");
    CHECK(waitFor([&]() { return ao->connected() && mbbo->connected() && fpwr->connected(); }, 5.0));
    CHECK(putNow(ao, client::Value(10.0)));
    CHECK(putNow(ao, client::Value(10.2)));     // within the PVA channel's deadband
    CHECK(putNow(ao, client::Value(11.0)));
    CHECK(putNow(mbbo, client::Value("High")));
    CHECK(putNow(fpwr, client::Value(42.0)));
    CHECK(waitFor([&]() { return hasValue(memory->parsed("XP:AO", "pva"), 11.0) && hasValue(memory->parsed("XP:AO", "ca"), 11.0); }, 3.0));

    const std::vector<JsonValue> pvaAo = memory->parsed("XP:AO", "pva");
    const std::vector<JsonValue> caAo = memory->parsed("XP:AO", "ca");
    CHECK(hasValue(pvaAo, 10.0) && !hasValue(pvaAo, 10.2));    // deadband 0.5
    CHECK(hasValue(caAo, 10.2));                                // no deadband on the CA channel
    /* Mode "both" with a deadband of 1000: monitor updates inside the band are
     * filtered unless the severity changes (95 is above HIHI 90: MAJOR); the
     * scan readings are the baseline and always stored. */
    auto alarmPv = ctx.channel("pva://CA:ALARM");
    CHECK(waitFor([&]() { return alarmPv->connected(); }, 5.0));
    CHECK(putNow(alarmPv, client::Value(2.0)));
    CHECK(putNow(alarmPv, client::Value(95.0)));
    CHECK(waitFor([&]() { return hasValue(memory->parsed("CA:ALARM", "pva"), 95.0); }, 3.0));
    CHECK(waitFor([&]() {
        int scans = 0;
        for(const JsonValue& doc : memory->parsed("CA:ALARM", "pva"))
            if(doc.get("acquisition") && doc.get("acquisition")->text == "scan")
                ++scans;
        return scans >= 2; }, 3.0));
    CHECK(archiver.statistics().filtered >= 1);
    const JsonValue& d = pvaAo.back();
    CHECK(d.get("t") && d.get("t")->get("$date") && d.get("t")->get("$date")->get("$numberLong"));
    CHECK(d.get("nsec") && d.get("time_source") && d.get("time_source")->text == "ioc");
    CHECK(d.get("type") && d.get("type")->text == "epics:nt/NTScalar:1.0");
    CHECK(d.get("severity") && d.get("message") && d.get("received"));
    CHECK(!caAo.back().get("type"));                            // CA: no pvAccess type

    CHECK(waitFor([&]() { for(const JsonValue& e : memory->parsed("MBB:MBBO")) if(e.get("value") && e.get("value")->get("choice") && e.get("value")->get("choice")->text == "High") return true; return false; }, 3.0));
    for(const JsonValue& e : memory->parsed("MBB:MBBO"))
        if(e.get("value") && e.get("value")->get("choice") && e.get("value")->get("choice")->text == "High")
        {
            CHECK(e.get("value")->get("index")->number == 2);
            CHECK(e.get("severity")->number == 1);              // TWSV MINOR
        }

    CHECK(waitFor([&]() { for(const JsonValue& e : memory->parsed("LLRF:CAV1")) { const JsonValue* s = e.get("structure");
        if(s && s->get("measurement") && s->get("measurement")->get("FPWR") && s->get("measurement")->get("FPWR")->number == 42.0) return true; } return false; }, 3.0));
    CHECK(memory->parsed("LLRF:CAV1").back().get("type")->text == "llrf:cavity");
    CHECK(!memory->parsed("LLRF:CAV1").back().get("value"));

    const std::size_t scans = memory->parsed("CNV:AO").size();
    std::this_thread::sleep_for(std::chrono::milliseconds(700));
    CHECK(memory->parsed("CNV:AO").size() >= scans + 2);       // every 0.2 s, without changes

    CHECK(memory->parsed("CA:SO").size() >= 1 && memory->parsed("CA:SO").back().get("value")->type == JsonValue::STRING);

    // ---- storage offline: spool, then replay in order ------------------------------------
    { std::lock_guard<std::mutex> l(memory->m); memory->fail = true; }
    for(int i = 0; i < 20; ++i)
        CHECK(putNow(ao, client::Value(200.0 + i)));
    CHECK(waitFor([&]() { return archiver.statistics().spooled >= 20; }, 3.0));
    CHECK(archiver.statistics().spoolFiles >= 1 && !archiver.statistics().lastError.empty());
    CHECK(!hasValue(memory->parsed("XP:AO", "pva"), 219.0));
    { std::lock_guard<std::mutex> l(memory->m); memory->fail = false; }
    CHECK(waitFor([&]() { const Statistics s = archiver.statistics(); return s.spoolFiles == 0 && s.replayed == s.spooled; }, 5.0));
    std::vector<double> back;
    for(const JsonValue& e : memory->parsed("XP:AO", "pva"))
        if(e.get("value") && e.get("value")->number >= 200)
            back.push_back(e.get("value")->number);
    CHECK(back.size() == 20);
    for(std::size_t i = 0; i < back.size(); ++i)
        CHECK(back[i] == 200.0 + i);                            // in order, none twice
    CHECK(archiver.statistics().dropped == 0);

    // ---- server restart: disconnected and connected events --------------------------------
    std::printf("RESTART\n");
    std::fflush(stdout);
    std::string line;
    std::getline(std::cin, line);
    CHECK(waitFor([&]() { return memory->parsed("XP:AO", "pva", "disconnected").size() >= 1; }, 10.0));
    CHECK(waitFor([&]() { return archiver.statistics().connected == 7; }, 15.0));
    CHECK(memory->parsed("XP:AO", "pva", "connected").size() >= 2);
    CHECK(waitFor([&]() { return ao->connected(); }, 10.0) && putNow(ao, client::Value(321.0)));
    CHECK(waitFor([&]() { return hasValue(memory->parsed("XP:AO", "pva"), 321.0); }, 5.0));

    // ---- stop: everything queued is stored --------------------------------------------------
    CHECK(putNow(ao, client::Value(400.0)));
    archiver.stop();
    CHECK(hasValue(memory->parsed("XP:AO", "pva"), 400.0) || hasValue(memory->parsed("XP:AO", "ca"), 400.0));
    CHECK(archiver.statistics().queued == 0);
    const Statistics final = archiver.statistics();
    CHECK(final.stored == memory->size() - final.replayed);   // every document accounted for once

    // ---- a full spool drops the oldest, and says so --------------------------------------------
    Config small;
    CHECK(parseConfig("{\"storage\": {\"spool_directory\": \"" + scratch + "/small\", \"max_spool_mb\": 0.002,"
                      " \"batch_size\": 5, \"flush_seconds\": 0.05}, \"pvs\": [\"XP:AO\"]}", small, err));
    MemoryStorage* offline = new MemoryStorage();
    offline->fail = true;
    Archiver limited(small, std::unique_ptr<Storage>(offline));
    limited.start();
    CHECK(waitFor([&]() { return limited.statistics().connected == 1; }, 5.0));
    for(int i = 0; i < 60; ++i)
        putNow(ao, client::Value(500.0 + i));
    CHECK(waitFor([&]() { return limited.statistics().dropped > 0; }, 5.0));
    limited.stop();

    // ---- file storage ------------------------------------------------------------------------------
    Config files;
    CHECK(parseConfig("{\"storage\": {\"type\": \"files\", \"directory\": \"" + scratch + "/archive\", \"spool_directory\": \""
                      + scratch + "/spool2\", \"flush_seconds\": 0.1}, \"pvs\": [\"XP:AO\"]}", files, err));
    Archiver toFiles(files, makeFileStorage(files.storage.directory));
    toFiles.start();
    CHECK(waitFor([&]() { return toFiles.statistics().connected == 1; }, 5.0));
    CHECK(putNow(ao, client::Value(600.0)));
    CHECK(waitFor([&]() { return toFiles.statistics().stored >= 2; }, 3.0));
    toFiles.stop();
    const std::vector<std::string> archived = listDir(scratch + "/archive");
    CHECK(archived.size() == 1 && archived[0].size() == 16 && archived[0].substr(10) == ".jsonl");
    std::ifstream in(scratch + "/archive/" + (archived.empty() ? std::string() : archived[0]));
    int lines = 0, valid = 0;
    while(std::getline(in, line))
    {
        ++lines;
        JsonValue v;
        if(parseJson(line, v, err) && v.get("meta"))
            ++valid;
    }
    CHECK(lines >= 2 && valid == lines);

    ctx.close();
    if(failures == 0)
        std::printf("ArchiverTest: PASS (configuration checks, CA and PVA channels, deadband, enum, group PV structure, "
                    "scan mode, storage offline: spool and in-order replay, server restart events, stop flushes, "
                    "spool limit, file storage)\n");
    else
        std::printf("ArchiverTest: FAIL (%d)\n", failures);
    return failures == 0 ? 0 : 1;
}
