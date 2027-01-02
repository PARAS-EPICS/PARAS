// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file DBLayerTest.cpp
 * @brief DBLayer test: codec, crypto, time parsing, and one conformance suite
 *        run against every backend that is reachable.
 *
 *     DBLayerTest \<scratch-dir>
 *         PARAS_TEST_PG_URI=postgresql://paras:secret@127.0.0.1:55432/paras_test
 *         PARAS_TEST_PG_MD5_URI=...      (optional: an md5-password user)
 *         PARAS_TEST_REDIS_URI=redis://127.0.0.1:56379/3
 *
 * The files backend always runs. tests/dblayer_test.py starts a private
 * PostgreSQL cluster (SCRAM-SHA-256 and md5 users) and redis-server and
 * sets the variables; without them those suites are reported as skipped.
 */
#include "DBLayer.h"
#include "Common/DBCrypto.h"
#include "Common/DBNet.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <string>
#include <vector>

using namespace paras::db;

static int failures = 0;
static int checks = 0;
#define CHECK(cond) do { ++checks; if(!(cond)) { ++failures; \
    std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); std::fflush(stdout); } } while(0)
#define CHECK_MSG(cond, msg) do { ++checks; if(!(cond)) { ++failures; \
    std::printf("FAIL %s:%d: %s (%s)\n", __FILE__, __LINE__, #cond, std::string(msg).c_str()); std::fflush(stdout); } } while(0)

static const TimeNs T0 = 1765000000LL * 1000000000LL + 123456789;   ///< 2025-12-06T05:46:40.123456789Z
static const TimeNs SEC = 1000000000LL;

static Sample scalar(const std::string& pv, TimeNs t, double v, int severity = 0)
{
    Sample s;
    s.pv = pv;
    s.protocol = "pva";
    s.archiver = "dbtest";
    s.event = "value";
    s.acquisition = "monitor";
    s.time = t;
    s.iocTime = true;
    s.receivedMs = t / 1000000 + 3;
    s.kind = Sample::NUMBER;
    s.numbers.assign(1, v);
    s.hasAlarm = true;
    s.severity = severity;
    s.status = severity ? 3 : 0;
    s.message = severity ? "HIGH" : "NO_ALARM";
    s.typeId = "epics:nt/NTScalar:1.0";
    return s;
}

/** @brief A waveform sample of `n` points. */
static Sample waveform(const std::string& pv, TimeNs t, std::size_t n, double scale)
{
    Sample s = scalar(pv, t, 0);
    s.array = true;
    s.numbers.clear();
    for(std::size_t i = 0; i < n; ++i)
        s.numbers.push_back(std::sin(i * 0.01) * scale + 1e-12 * i);
    if(n > 10)
    {
        s.numbers[3] = std::numeric_limits<double>::quiet_NaN();
        s.numbers[4] = std::numeric_limits<double>::infinity();
        s.numbers[5] = 0.1;                   // needs 17 digits to read back exactly
    }
    s.typeId = "epics:nt/NTScalarArray:1.0";
    return s;
}

/** @brief True for equal arrays (NaN equals NaN). */
static bool sameNumbers(const std::vector<double>& a, const std::vector<double>& b)
{
    if(a.size() != b.size())
        return false;
    for(std::size_t i = 0; i < a.size(); ++i)
    {
        if(std::isnan(a[i]) && std::isnan(b[i]))
            continue;
        if(a[i] != b[i])
        {
            /* JSON-based stores keep non-finite values as NaN (null). */
            if(std::isinf(a[i]) && std::isnan(b[i]))
                continue;
            return false;
        }
    }
    return true;
}

// ---- Unit tests ---------------------------------------------------------------------

/** @brief SHA/MD5/HMAC/base64 known answers. */
static void testCrypto()
{
    using namespace paras::db::crypto;
    CHECK(md5Hex("") == "d41d8cd98f00b204e9800998ecf8427e");
    CHECK(md5Hex("The quick brown fox jumps over the lazy dog") == "9e107d9d372bb6826bd81d3542a419d6");
    CHECK(toHex(sha256("abc")) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(toHex(sha256(std::string(1000, 'a'))) == "41edece42d63e8d9bf515a9ba6932e1c20cbc9f5a5d134645adb5db1b9737ea3");
    CHECK(toHex(hmacSha256("Jefe", "what do ya want for nothing?")) ==
          "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");
    CHECK(toHex(pbkdf2Sha256("password", "salt", 1)) == "120fb6cffcf8b32c43e7225256c4f837a86548c92ccc35480805987cb70be17b");
    CHECK(toHex(pbkdf2Sha256("password", "salt", 4096)) == "c5e478d59288c841aa530db6845c4c8d962893a001ce4e11a4963873aa98134a");
    std::string d;
    CHECK(base64Encode("foobar") == "Zm9vYmFy" && base64Encode("fo") == "Zm8=" && base64Encode("f") == "Zg==");
    CHECK(base64Decode("Zm9vYmFy", d) && d == "foobar" && base64Decode("Zm8=", d) && d == "fo");
    CHECK(!base64Decode("Zm9v!", d));
    CHECK(randomBytes(18).size() == 18 && randomBytes(18) != randomBytes(18));
}

/** @brief URI parsing. */
static void testUri()
{
    Uri u;
    std::string err;
    CHECK(parseUri("postgresql://pa%40ras:se:cret@db.local:5433/arch?sslmode=disable", u, err));
    CHECK(u.scheme == "postgresql" && u.user == "pa@ras" && u.password == "se:cret" && u.hasPassword &&
          u.host == "db.local" && u.port == 5433 && u.path == "arch" && u.query["sslmode"] == "disable");
    CHECK(parseUri("redis://localhost", u, err) && u.port == 0 && u.path.empty() && !u.hasPassword);
    CHECK(parseUri("redis://:pw@h:6380/2", u, err) && u.user.empty() && u.password == "pw" && u.path == "2");
    CHECK(!parseUri("localhost:5432", u, err) && !parseUri("redis://h:99999", u, err));
    CHECK(redactUri("postgresql://u:secret@h/db") == "postgresql://u:***@h/db");
    CHECK(redactUri("redis://h:6379/0") == "redis://h:6379/0");
}

/** @brief Time parsing and formatting. */
static void testTime()
{
    TimeNs t;
    std::string err;
    CHECK(parseTime("2026-12-06T08:15:30Z", t, err) && t == 1796544930LL * SEC);
    CHECK(parseTime("2026-12-06T13:45:30.25+05:30", t, err) && t == 1796544930LL * SEC + 250000000);
    CHECK(parseTime("2026-12-06 08:15:30.000000001", t, err) && t == 1796544930LL * SEC + 1);
    CHECK(parseTime("2026-12-06", t, err) && t == 1796515200LL * SEC);
    CHECK(parseTime("1765000000.5", t, err) && t == 1765000000LL * SEC + 500000000);
    const TimeNs now = nowNs();
    CHECK(parseTime("now", t, err) && std::llabs(t - now) < 5 * SEC);
    CHECK(parseTime("now-10m", t, err) && std::llabs(t - (now - 600 * SEC)) < 5 * SEC);
    CHECK(parseTime("-3600", t, err) && std::llabs(t - (now - 3600 * SEC)) < 5 * SEC);
    CHECK(!parseTime("yesterday", t, err) && !parseTime("2026-13-01", t, err) && !parseTime("now+5m", t, err));
    CHECK(formatTime(1796544930LL * SEC + 250000000) == "2026-12-06T08:15:30.250000000Z");
    TimeNs back;
    CHECK(parseTime(formatTime(T0), back, err) && back == T0);
}

/** @brief Document encode/decode round trips. */
static void testCodec()
{
    std::string err;
    /* The archiver's own document (makeDocument) decodes and encodes back unchanged. */
    const std::string doc =
        "{\"t\":{\"$date\":{\"$numberLong\":\"1765000000123\"}},\"nsec\":123456789,\"meta\":{\"pv\":\"A:B\","
        "\"protocol\":\"pva\",\"archiver\":\"x\"},\"event\":\"value\",\"acquisition\":\"monitor\",\"value\":12.5,"
        "\"type\":\"epics:nt/NTScalar:1.0\",\"severity\":1,\"status\":3,\"message\":\"HIGH\","
        "\"received\":{\"$date\":{\"$numberLong\":\"1765000000130\"}},\"time_source\":\"ioc\"}";
    Sample s;
    CHECK_MSG(decodeDocument(doc, s, err), err);
    CHECK(s.pv == "A:B" && s.time == T0 && s.kind == Sample::NUMBER && !s.array && s.numbers[0] == 12.5);
    CHECK(s.hasAlarm && s.severity == 1 && s.status == 3 && s.message == "HIGH" && s.iocTime && s.receivedMs == 1765000000130LL);
    CHECK(encodeDocument(s) == doc);

    /* Waveform, string array, enum, structure, connection event. */
    Sample w = waveform("W", T0, 50, 2.0);
    Sample w2;
    CHECK(decodeDocument(encodeDocument(w), w2, err) && w2.isWaveform() && sameNumbers(w.numbers, w2.numbers));
    Sample a = scalar("S", T0, 0);
    a.kind = Sample::STRING;
    a.array = true;
    a.strings = {"one", "t\"wo", "\xe2\x82\xac"};
    Sample a2;
    CHECK(decodeDocument(encodeDocument(a), a2, err) && a2.kind == Sample::STRING && a2.array && a2.strings == a.strings);
    Sample e = scalar("E", T0, 0);
    e.kind = Sample::ENUM;
    e.enumIndex = 2;
    e.enumChoice = "Remote";
    e.structureJson = "{\"value\":{\"index\":2,\"choices\":[\"Off\",\"Local\",\"Remote\"]}}";
    Sample e2;
    CHECK(decodeDocument(encodeDocument(e), e2, err) && e2.kind == Sample::ENUM && e2.enumIndex == 2 &&
          e2.enumChoice == "Remote" && e2.structureJson == e.structureJson);
    Sample c;
    c.pv = "C";
    c.event = "disconnected";
    c.time = T0;
    c.receivedMs = T0 / 1000000;
    Sample c2;
    CHECK(decodeDocument(encodeDocument(c), c2, err) && c2.event == "disconnected" && c2.kind == Sample::NONE &&
          !c2.hasAlarm && !c2.iocTime);

    /* Before 1970 (negative times) and MongoDB relaxed/canonical JSON. */
    Sample old = scalar("O", -1500000001LL, 1);
    Sample old2;
    CHECK(decodeDocument(encodeDocument(old), old2, err) && old2.time == old.time);
    Sample m;
    CHECK(decodeDocument("{\"_id\":{\"$oid\":\"0123\"},\"t\":{\"$date\":\"2025-12-06T05:46:40.123Z\"},\"nsec\":{\"$numberInt\":\"123456789\"},"
                         "\"meta\":{\"pv\":\"M\"},\"event\":\"value\",\"value\":[{\"$numberDouble\":\"NaN\"},1.5,{\"$numberInt\":\"2\"}]}",
                         m, err));
    CHECK(m.time == T0 && m.isWaveform() && m.numbers.size() == 3 && std::isnan(m.numbers[0]) && m.numbers[2] == 2);
    CHECK(!decodeDocument("{\"meta\":{}}", m, err) && !decodeDocument("[1]", m, err) && !decodeDocument("{", m, err));

    /* valueJson / setValueJson. */
    Sample v;
    CHECK(v.setValueJson("[1,2,3]", err) && v.isWaveform() && v.count() == 3 && v.valueJson() == "[1,2,3]");
    CHECK(v.setValueJson("{\"index\":1,\"choice\":\"On\"}", err) && v.kind == Sample::ENUM && v.count() == 1);
    CHECK(v.setValueJson("\"x\"", err) && v.kind == Sample::STRING && v.valueJson() == "\"x\"");

    /* Snapshot round trip. */
    Snapshot snap;
    snap.info.id = "id-1";
    snap.info.name = "RFQ";
    snap.info.comment = "before conditioning";
    snap.info.author = "op";
    snap.info.created = T0 + 7;
    snap.info.at = T0;
    snap.values.push_back(s);
    snap.values.push_back(w);
    snap.missing.push_back("GONE:PV");
    Snapshot back;
    CHECK(decodeSnapshot(encodeSnapshot(snap), back, err));
    CHECK(back.info.id == "id-1" && back.info.name == "RFQ" && back.info.created == T0 + 7 && back.info.at == T0 &&
          back.values.size() == 2 && back.info.count == 2 && back.missing.size() == 1 &&
          sameNumbers(w.numbers, back.values[1].numbers));

    /* removeDuplicates keeps distinct events of equal time. */
    std::vector<Sample> d = {scalar("D", T0, 1), scalar("D", T0, 1), scalar("D", T0, 2), scalar("D", T0 + 1, 1)};
    removeDuplicates(d);
    CHECK(d.size() == 3);
    CHECK(newSnapshotId(T0) != newSnapshotId(T0) && newSnapshotId(T0).compare(0, 16, "20251206T054640Z") == 0);
}

// ---- Backend conformance --------------------------------------------------------------

static std::string suiteName;

/**
 * @brief The checks every store must pass (write, history, latest, valuesAt,
 *        snapshots).
 */
static void conformance(IArchiveStore& store, bool exactNonFinite)
{
    std::string err;
    const std::string P = "DBT:" + suiteName + ":";
    std::vector<Sample> batch;
    /* Ten scalar readings a second apart, an alarm in the middle. */
    for(int i = 0; i < 10; ++i)
        batch.push_back(scalar(P + "AI", T0 + i * SEC, 1.5 * i, i == 5 ? 2 : 0));
    batch.push_back(waveform(P + "WF", T0 + 2 * SEC, 4096, 3.0));
    batch.push_back(waveform(P + "WF", T0 + 6 * SEC, 4096, -1.0));
    Sample str = scalar(P + "SI", T0 + 1 * SEC, 0);
    str.kind = Sample::STRING;
    str.strings.assign(1, "it's \"quoted\" \\ and \xe2\x82\xac");
    batch.push_back(str);
    Sample sa = str;
    sa.pv = P + "SA";
    sa.array = true;
    sa.strings = {"a", "", "c,d"};
    batch.push_back(sa);
    Sample en = scalar(P + "MBBI", T0 + 3 * SEC, 0);
    en.kind = Sample::ENUM;
    en.enumIndex = 1;
    en.enumChoice = "Remote";
    en.structureJson = "{\"value\":{\"index\":1,\"choices\":[\"Local\",\"Remote\"]},\"alarm\":{\"severity\":0}}";
    batch.push_back(en);
    Sample down;
    down.pv = P + "AI";
    down.protocol = "pva";
    down.archiver = "dbtest";
    down.event = "disconnected";
    down.time = T0 + 9 * SEC + 500000000;
    down.receivedMs = down.time / 1000000;
    batch.push_back(down);
    CHECK_MSG(store.write(batch, err), err);
    /* The same documents again (a spool replay after a partial failure). */
    std::vector<Sample> again(batch.begin(), batch.begin() + 3);
    CHECK_MSG(store.write(again, err), err);
    /* Written as archive documents, as the archiver does. */
    std::vector<std::string> docs;
    docs.push_back(encodeDocument(scalar(P + "AI", T0 + 20 * SEC, 99)));
    docs.push_back("not json");
    CHECK_MSG(store.writeDocuments(docs, err), err);

    std::vector<std::string> pvs;
    CHECK_MSG(store.listPVs(pvs, err), err);
    int mine = 0;
    for(std::size_t i = 0; i < pvs.size(); ++i)
        if(pvs[i].compare(0, P.size(), P) == 0)
            ++mine;
    CHECK_MSG(mine == 5, std::to_string(mine));

    /* History: ordered, duplicates removed, time window inclusive, events kept. */
    HistoryQuery q;
    q.pv = P + "AI";
    std::vector<Sample> h;
    CHECK_MSG(store.history(q, h, err), err);
    CHECK_MSG(h.size() == 12, std::to_string(h.size()));
    bool ordered = true;
    for(std::size_t i = 1; i < h.size(); ++i)
        ordered = ordered && h[i - 1].time <= h[i].time;
    CHECK(ordered);
    if(h.size() == 12)
    {
        CHECK(h[0].time == T0 && h[0].numbers[0] == 0 && h[5].severity == 2 && h[5].message == "HIGH");
        CHECK(h[10].event == "disconnected" && h[10].kind == Sample::NONE && !h[10].hasAlarm);
        CHECK(h[11].numbers[0] == 99 && h[0].acquisition == "monitor" && h[0].iocTime && h[0].receivedMs == T0 / 1000000 + 3);
        CHECK(h[0].typeId == "epics:nt/NTScalar:1.0" && h[0].protocol == "pva" && h[0].archiver == "dbtest");
    }
    q.start = T0 + 2 * SEC;
    q.end = T0 + 4 * SEC;
    CHECK(store.history(q, h, err) && h.size() == 3 && h[0].numbers[0] == 3.0);
    q.start = T0 + 2 * SEC + 1;       // ns precision
    CHECK(store.history(q, h, err) && h.size() == 2);
    q.start = kTimeMin;
    q.end = kTimeMax;
    q.limit = 4;
    CHECK(store.history(q, h, err) && h.size() == 4 && h[3].time == T0 + 3 * SEC);
    q.limit = 0;
    q.valuesOnly = true;
    CHECK(store.history(q, h, err) && h.size() == 11);
    q.pv = P + "NOPE";
    CHECK(store.history(q, h, err) && h.empty());

    /* latest(): the value at or before a time, connection events skipped. */
    Sample s;
    bool found = false;
    CHECK(store.latest(P + "AI", T0 + 4 * SEC + 500000000, s, found, err) && found && s.numbers[0] == 6.0);
    CHECK(store.latest(P + "AI", T0 + 4 * SEC, s, found, err) && found && s.time == T0 + 4 * SEC);
    CHECK(store.latest(P + "AI", T0 + 4 * SEC - 1, s, found, err) && found && s.time == T0 + 3 * SEC);
    CHECK(store.latest(P + "AI", T0 + 15 * SEC, s, found, err) && found && s.numbers[0] == 13.5);
    CHECK(store.latest(P + "AI", T0 - 1, s, found, err) && !found);
    CHECK(store.latest(P + "NOPE", T0 + 15 * SEC, s, found, err) && !found);

    /* Waveforms stored natively and read back bit for bit (NaN kept). */
    CHECK(store.latest(P + "WF", T0 + 5 * SEC, s, found, err) && found);
    const Sample wf = waveform(P + "WF", 0, 4096, 3.0);
    CHECK(s.isWaveform() && s.numbers.size() == 4096);
    CHECK(sameNumbers(wf.numbers, s.numbers));
    if(exactNonFinite)
        CHECK(s.numbers.size() > 4 && std::isinf(s.numbers[4]));
    CHECK(s.numbers.size() > 5 && s.numbers[5] == 0.1 && s.typeId == "epics:nt/NTScalarArray:1.0");
    CHECK(store.latest(P + "WF", T0 + 7 * SEC, s, found, err) && found && s.numbers.size() > 1 && s.numbers[1] < 0);

    /* Strings, string arrays, enums and structures. */
    CHECK(store.latest(P + "SI", T0 + 10 * SEC, s, found, err) && found && s.kind == Sample::STRING && !s.array &&
          s.strings[0] == str.strings[0]);
    CHECK(store.latest(P + "SA", T0 + 10 * SEC, s, found, err) && found && s.kind == Sample::STRING && s.array &&
          s.strings == sa.strings);
    CHECK(store.latest(P + "MBBI", T0 + 10 * SEC, s, found, err) && found && s.kind == Sample::ENUM &&
          s.enumIndex == 1 && s.enumChoice == "Remote" && s.structureJson.find("\"choices\"") != std::string::npos);

    /* Machine snapshot from the archive (MASAR). */
    Snapshot snap;
    std::vector<std::string> want = {P + "AI", P + "WF", P + "MBBI", P + "SI", P + "NEVER"};
    CHECK_MSG(store.valuesAt(want, T0 + 5 * SEC, snap, err), err);
    CHECK(snap.values.size() == 4 && snap.missing.size() == 1 && snap.missing[0] == P + "NEVER");
    snap.info.name = P + "GROUP";
    snap.info.comment = "conformance";
    snap.info.author = "test";
    snap.info.created = T0 + 100 * SEC;
    std::string id1, id2;
    CHECK_MSG(store.saveSnapshot(snap, id1, err), err);
    snap.info.created = T0 + 200 * SEC;
    snap.info.comment = "second";
    CHECK_MSG(store.saveSnapshot(snap, id2, err), err);
    CHECK(!id1.empty() && id1 != id2);
    Snapshot dup = snap;
    dup.info.id = id1;
    std::string id3;
    CHECK(!store.saveSnapshot(dup, id3, err) && !err.empty());   // an existing id: refused
    std::vector<SnapshotInfo> list;
    CHECK_MSG(store.listSnapshots(P + "GROUP", list, err), err);
    CHECK_MSG(list.size() == 2, std::to_string(list.size()));
    if(list.size() == 2)
        CHECK(list[0].id == id2 && list[1].id == id1 && list[0].count == 4 && list[0].at == T0 + 5 * SEC &&
              list[0].created == T0 + 200 * SEC && list[0].comment == "second");
    Snapshot loaded;
    CHECK(store.loadSnapshot(id1, loaded, found, err) && found);
    CHECK(loaded.info.id == id1 && loaded.values.size() == 4 && loaded.missing.size() == 1 && loaded.info.at == T0 + 5 * SEC);
    bool waveformOk = false;
    for(std::size_t i = 0; i < loaded.values.size(); ++i)
        if(loaded.values[i].pv == P + "WF")
            waveformOk = loaded.values[i].numbers.size() == 4096 && loaded.values[i].numbers[5] == 0.1;
    CHECK(waveformOk);
    CHECK(store.loadSnapshot("no-such-id", loaded, found, err) && !found);
}


/** @brief The number of files under `dir` ending in `suffix`. */
static std::size_t countFiles(const std::string& dir, const std::string& suffix)
{
    std::string cmd = "find '" + dir + "' -name '*" + suffix + "' 2>/dev/null | wc -l";
    FILE* p = popen(cmd.c_str(), "r");
    unsigned long n = 0;
    if(p)
    {
        if(std::fscanf(p, "%lu", &n) != 1)
            n = 0;
        pclose(p);
    }
    return n;
}

/** @brief The chunk store: shapes, partitions, stages and retention. */
static void testChunks(const std::string& scratch)
{
    std::string err;
    const std::string root = scratch + "/chunks2";
    if(std::system(("rm -rf '" + root + "'").c_str()) != 0)
        std::printf("cannot clear %s\n", root.c_str());
    StoreConfig c;
    c.type = "chunks";
    StageConfig sts, mts;
    sts.name = "sts"; sts.directory = root + "/sts"; sts.partition = "hour";
    mts.name = "mts"; mts.directory = root + "/mts"; mts.partition = "day"; mts.retentionDays = 7;
    c.stages = {sts, mts};
    c.moveGraceSeconds = 60;
    std::unique_ptr<IArchiveStore> st = createStore(c, err);
    CHECK_MSG(st != 0, err);
    if(!st)
        return;
    /* Element types kept: float waveform as f32, short as i16 (with clamping). */
    std::vector<Sample> b;
    for(int i = 0; i < 6; ++i)                       // three hours, two per hour
    {
        Sample w = waveform("CH:WF", T0 + i * 1800 * SEC, 4096, 2.0);
        w.elementType = "f32";
        b.push_back(w);
    }
    Sample sh = waveform("CH:SHORT", T0, 16, 1.0);
    sh.elementType = "i16";
    for(std::size_t i = 0; i < sh.numbers.size(); ++i)
        sh.numbers[i] = static_cast<double>(i) * 3000 - 20000;      // beyond 32767 clamps
    b.push_back(sh);
    b.push_back(scalar("CH:AI", T0 + 10 * SEC, 4.5, 1));
    CHECK_MSG(st->write(b, err), err);
    Sample s;
    bool found = false;
    CHECK(st->latest("CH:WF", T0 + 2000 * SEC, s, found, err) && found && s.time == T0 + 1800 * SEC);
    CHECK(s.elementType == "f32" && s.numbers.size() == 4096 && s.numbers[5] == static_cast<double>(0.1f) &&
          std::isnan(s.numbers[3]) && std::isinf(s.numbers[4]));
    CHECK(st->latest("CH:SHORT", T0, s, found, err) && found && s.elementType == "i16" && s.numbers[1] == -17000 &&
          s.numbers[15] == 25000 && s.numbers[13] == 19000);
    CHECK(countFiles(root + "/sts", ".f32x4096.dat") == 4 && countFiles(root + "/sts", ".i16x16.dat") == 1);   // 05..08 h
    /* NumPy layout: data = records x 4096 x 4 bytes, index = 16 bytes per record. */
    CHECK(countFiles(root + "/sts", ".idx") == 5);

    /* Stage move: hour partitions ended long ago move into one day file. */
    std::unique_ptr<IArchiveStore> mover = createStore(c, err);
    std::string report;
    CHECK_MSG(mover->maintain(T0 + 10 * 3600 * SEC, report, err), err);
    CHECK(report.find("moved") != std::string::npos);
    st.reset();                                      // the writer's idle files are closed now
    st = createStore(c, err);
    CHECK_MSG(mover->maintain(T0 + 10 * 3600 * SEC, report, err), err);
    CHECK(countFiles(root + "/sts", ".dat") == 0 && countFiles(root + "/mts", ".f32x4096.dat") >= 1);
    HistoryQuery q;
    q.pv = "CH:WF";
    std::vector<Sample> h;
    CHECK(st->history(q, h, err) && h.size() == 6);
    if(h.size() == 6)
        CHECK(h[0].time == T0 && h[5].time == T0 + 5 * 1800 * SEC && h[5].numbers.size() == 4096);
    CHECK(st->latest("CH:AI", T0 + 20 * SEC, s, found, err) && found && s.numbers[0] == 4.5 && s.severity == 1);

    /* Late data for a moved hour lands in stage 0 again and is read with the rest. */
    Sample late = waveform("CH:WF", T0 + 60 * SEC, 4096, 1.0);
    late.elementType = "f32";
    CHECK(st->write(std::vector<Sample>(1, late), err));
    CHECK(st->history(q, h, err) && h.size() == 7 && h[1].time == T0 + 60 * SEC);

    /* A crash mid-record: a partial record is cut when the file is opened again. */
    {
        const std::string cmd = "for f in $(find '" + root + "/sts' -name '*.f32x4096.dat'); do head -c 1000 /dev/urandom >> $f; done";
        if(std::system(cmd.c_str()) != 0)
            std::printf("cannot corrupt\n");
        std::unique_ptr<IArchiveStore> w2 = createStore(c, err);
        Sample next = late;
        next.time += SEC;
        CHECK(w2->write(std::vector<Sample>(1, next), err));
        CHECK(w2->history(q, h, err) && h.size() == 8 && h[2].time == T0 + 61 * SEC && h[2].numbers.size() == 4096 &&
              h[2].numbers[5] == static_cast<double>(0.1f));
    }

    /* A crash mid-move: the journal undoes the partial append, the move is redone. */
    {
        std::unique_ptr<IArchiveStore> w3 = createStore(c, err);
        w3.reset();
        st.reset();
        const std::string day = root + "/mts/pv/CH:WF";
        const std::string cmd = "cd '" + day + "' && f=$(ls *.f32x4096.dat | head -1) && "
                                "echo \"$f $(stat -c %s $f)\" > .$(echo $f | cut -d. -f1).move && "
                                "head -c 5000 /dev/urandom >> $f";
        CHECK(std::system(cmd.c_str()) == 0);
        CHECK_MSG(mover->maintain(T0 + 10 * 3600 * SEC, report, err), err);
        st = createStore(c, err);
        CHECK(st->history(q, h, err) && h.size() == 8);
        CHECK(countFiles(root + "/mts", ".move") == 0);
    }

    /* Retention: after 7 days the medium-term partitions are deleted. */
    CHECK_MSG(mover->maintain(nowNs(), report, err), err);
    CHECK(report.find("deleted") != std::string::npos);
    CHECK(st->history(q, h, err) && h.empty());

    /* Configuration checks. */
    StoreConfig badc = c;
    badc.stages[1].partition = "hour";
    badc.stages[0].partition = "day";
    CHECK(!createStore(badc, err) && err.find("finer") != std::string::npos);
    badc = c;
    badc.stages[0].partition = "week";
    CHECK(!createStore(badc, err));
    badc = c;
    badc.stages[0].directory.clear();
    CHECK(!createStore(badc, err));
    std::printf("  %-12s %s\n", "chunks-stages", "checked");
}

/** @brief A store on a dead server must fail cleanly, not hang. */
static void runNetworkFailure(const std::string& type, const std::string& uri)
{
    StoreConfig c;
    c.type = type;
    c.uri = uri;
    c.timeoutSeconds = 2;
    std::string err;
    std::unique_ptr<IArchiveStore> st = createStore(c, err);
    CHECK_MSG(st != 0, err);
    if(!st)
        return;
    std::vector<Sample> b(1, scalar("X", T0, 1));
    err.clear();
    CHECK(!st->write(b, err) && !err.empty());     // nothing listening: an error, no crash, no hang
    std::vector<std::string> pvs;
    CHECK(!st->listPVs(pvs, err));
}

/** @brief Run the conformance checks on one store. */
static void runSuite(const std::string& name, const StoreConfig& c, bool exactNonFinite)
{
    suiteName = name;
    std::string err;
    std::unique_ptr<IArchiveStore> store = createStore(c, err);
    CHECK_MSG(store != 0, name + ": " + err);
    if(!store)
        return;
    const int before = failures;
    conformance(*store, exactNonFinite);
    std::printf("  %-12s %s  (%s)\n", name.c_str(), failures == before ? "ok" : "FAILED", store->describe().c_str());
}

int main(int argc, char** argv)
{
    const std::string scratch = argc > 1 ? argv[1] : "/tmp/dblayer-test";
    testCrypto();
    testUri();
    testTime();
    testCodec();
    std::printf("DBLayerTest: unit checks done (%d checks, %d failures)\n", checks, failures);

    std::vector<std::string> ran, skipped;
    {
        StoreConfig c;
        c.type = "files";
        c.directory = scratch + "/files";
        if(std::system(("rm -rf '" + c.directory + "'").c_str()) != 0)
            std::printf("cannot clear %s\n", c.directory.c_str());
        runSuite("files", c, false);
        ran.push_back("files");
    }
    {
        StoreConfig c;
        c.type = "chunks";
        c.directory = scratch + "/chunks";
        if(std::system(("rm -rf '" + c.directory + "'").c_str()) != 0)
            std::printf("cannot clear %s\n", c.directory.c_str());
        runSuite("chunks", c, true);
        ran.push_back("chunks");
        testChunks(scratch);
        ran.push_back("chunks stages/move/retention/recovery");
    }
    std::string err;
    StoreConfig bad;
    bad.type = "oracle";
    CHECK(!createStore(bad, err) && err.find("unknown storage type") != std::string::npos);
    bad.type = "postgresql";
    bad.collection = "bad name;drop";
    CHECK(!backendAvailable("postgresql") || (!createStore(bad, err) && err.find("table name") != std::string::npos));

    if(const char* pg = std::getenv("PARAS_TEST_PG_URI"))
    {
        StoreConfig c;
        c.type = "postgresql";
        c.uri = pg;
        c.collection = "dbtest_samples";
        runSuite("postgresql", c, true);
        ran.push_back("postgresql(scram)");
        if(const char* md5 = std::getenv("PARAS_TEST_PG_MD5_URI"))
        {
            c.uri = md5;
            c.collection = "archive.dbtest_md5";   // a schema-qualified table
            runSuite("pg-md5", c, true);
            ran.push_back("postgresql(md5, schema.table)");
        }
        c.uri = pg;
        c.password = "wrong";
        std::unique_ptr<IArchiveStore> s = createStore(c, err);
        std::vector<std::string> pvs;
        CHECK(s && !s->listPVs(pvs, err) && err.find("password") != std::string::npos);
        runNetworkFailure("postgresql", "postgresql://paras@127.0.0.1:1/x");
    }
    else
        skipped.push_back("postgresql (PARAS_TEST_PG_URI not set)");

    if(const char* redis = std::getenv("PARAS_TEST_REDIS_URI"))
    {
        StoreConfig c;
        c.type = "redis";
        c.uri = redis;
        c.prefix = "dbtest";
        runSuite("redis", c, true);
        ran.push_back("redis");
        /* A time stamp going backwards still stores (and is found by history). */
        std::unique_ptr<IArchiveStore> s = createStore(c, err);
        std::vector<Sample> b = {scalar("DBT:BACK", T0 + 10 * SEC, 1), scalar("DBT:BACK", T0 + 5 * SEC, 2)};
        CHECK_MSG(s && s->write(b, err), err);
        HistoryQuery q;
        q.pv = "DBT:BACK";
        std::vector<Sample> h;
        CHECK(s->history(q, h, err) && h.size() == 2 && h[0].numbers[0] == 2 && h[0].time == T0 + 5 * SEC);
        runNetworkFailure("redis", "redis://127.0.0.1:1/0");
    }
    else
        skipped.push_back("redis (PARAS_TEST_REDIS_URI not set)");

    std::printf("DBLayerTest: %s (%d checks; backends: ", failures ? "FAIL" : "PASS", checks);
    for(std::size_t i = 0; i < ran.size(); ++i)
        std::printf("%s%s", i ? ", " : "", ran[i].c_str());
    for(std::size_t i = 0; i < skipped.size(); ++i)
        std::printf("; skipped %s", skipped[i].c_str());
    std::printf(")\n");
    return failures ? 1 : 0;
}
