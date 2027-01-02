// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file TimeStampTest.cpp
 * @brief Record timestamps (IOC/RecordTimeStamp.h, OSAL/OSALTime.h).
 *
 * - OSAL Linux clock tracks the system clock; setCurrentTime() is refused;
 *   a registered time provider overrides the default and can be removed.
 * - The IOC stamps records after processing and after a successful PUT,
 *   with the time from the OSAL clock / provider.
 * - A failed PUT rolls the timestamp back with the value.
 * - TSE -2 leaves the timestamp to device support; unsupported TSE values
 *   are rejected at load.
 * - No timestamp without a valid time: the previous one is kept.
 */
#include "DeviceSupportDBD.h"
#include "OSALTime.h"
#include "PARASIOC.h"
#include "PARASRegisterRecordDeviceDriver.h"
#include "PVDatabase.h"
#include "PVRecord.h"

#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <time.h>
#include <string>
#include <vector>

#define CHECK(cond) do { if(!(cond)) { \
    std::printf("TimeStampTest FAILED %s:%d: %s\n", __FILE__, __LINE__, #cond); \
    std::exit(1); } } while(0)

using pva::osal::TimeStamp;

namespace {

TimeStamp g_fixed(1700000000, 123456789);
bool g_providerValid = true;

/** @brief A time provider that gives a fixed time. */
bool fixedProvider(TimeStamp& now, void* context)
{
    ++*static_cast<int*>(context);
    if(!g_providerValid)
        return false;
    now = g_fixed;
    return true;
}

/** @brief The time stamp of record `name`. */
TimeStamp stampOf(PARASIOC& ioc, const std::string& name)
{
    PVSnapshot snap;
    CHECK(ioc.get(name, snap));
    const PVValue::Node* s = snap.value.find("timeStamp.secondsPastEpoch");
    const PVValue::Node* n = snap.value.find("timeStamp.nanoseconds");
    CHECK(s != 0 && n != 0);
    return TimeStamp(s->int64Value, n->int32Value);
}

/** @brief True when the two are equal (NaN equals NaN). */
bool same(const TimeStamp& a, const TimeStamp& b)
{
    return a.secondsPastEpoch == b.secondsPastEpoch && a.nanoseconds == b.nanoseconds;
}

/** @brief A record definition of `type` and `name`. */
DBRecordDef record(const std::string& type, const std::string& name)
{
    DBRecordDef def;
    def.type = type;
    def.name = name;
    def.fields["DTYP"] = "Soft Channel";
    def.fields["VAL"] = "0";
    if(type == "bi" || type == "bo")
    {
        def.fields["ZNAM"] = "OFF";
        def.fields["ONAM"] = "ON";
    }
    return def;
}

/** @brief Checks: osal clock. */
void testOsalClock()
{
    /* Compare with the same precise clock: std::time() may use a coarse
     * clock that lags a few ms, which fails this check just after a second
     * boundary. */
    TimeStamp t;
    timespec ts;
    ::clock_gettime(CLOCK_REALTIME, &ts);
    const std::time_t before = ts.tv_sec;
    CHECK(pva::osal::getCurrentTime(t));
    ::clock_gettime(CLOCK_REALTIME, &ts);
    const std::time_t after = ts.tv_sec;
    CHECK(t.secondsPastEpoch >= before && t.secondsPastEpoch <= after);
    CHECK(t.nanoseconds >= 0 && t.nanoseconds <= 999999999);
    CHECK(pva::osal::timeAvailable());
    CHECK(!pva::osal::setCurrentTime(TimeStamp(1, 0)));   /* Linux: OS owns clock */

    int calls = 0;
    pva::osal::setTimeProvider(&fixedProvider, &calls);
    CHECK(pva::osal::getCurrentTime(t) && same(t, g_fixed) && calls == 1);
    g_providerValid = false;
    CHECK(!pva::osal::getCurrentTime(t));
    g_providerValid = true;
    pva::osal::setTimeProvider(0, 0);
    CHECK(pva::osal::getCurrentTime(t) && t.secondsPastEpoch >= before);
}

/** @brief Checks: IOC. */
void testIoc()
{
    CHECK(PARAS_registerRecordDeviceDriver());
    CHECK(PARAS_loadDeviceSupportDBD(PARAS_DEFAULT_DBD));

    PVDatabase database;
    PARASIOC ioc(database);

    std::vector<DBRecordDef> defs;
    defs.push_back(record("ai", "TS:AI"));
    DBRecordDef dev = record("ai", "TS:AI:DEVTIME");
    dev.fields["TSE"] = "-2";
    defs.push_back(dev);
    DBRecordDef explicitZero = record("ai", "TS:AI:TSE0");
    explicitZero.fields["TSE"] = " 0 ";
    defs.push_back(explicitZero);
    defs.push_back(record("bi", "TS:BI"));
    CHECK(ioc.loadRecords(defs));

    /* Never processed: no timestamp yet. */
    CHECK(same(stampOf(ioc, "TS:AI"), TimeStamp()));

    /* Processing stamps with the provider's time. */
    int calls = 0;
    pva::osal::setTimeProvider(&fixedProvider, &calls);
    CHECK(ioc.processRecord("TS:AI"));
    CHECK(same(stampOf(ioc, "TS:AI"), g_fixed));
    CHECK(ioc.processRecord("TS:AI:TSE0"));
    CHECK(same(stampOf(ioc, "TS:AI:TSE0"), g_fixed));

    /* TSE -2: the IOC never touches the timestamp. */
    CHECK(ioc.processRecord("TS:AI:DEVTIME"));
    CHECK(same(stampOf(ioc, "TS:AI:DEVTIME"), TimeStamp()));

    /* PUT stamps after a successful write + process, overriding any
     * timestamp the client sent. */
    g_fixed = TimeStamp(1700000100, 5);
    PVValue put;
    put.setFloat64("value", 3.5);
    put.setInt64("timeStamp.secondsPastEpoch", 99);
    CHECK(ioc.put("TS:AI", put));
    CHECK(same(stampOf(ioc, "TS:AI"), g_fixed));

    /* A failed PUT (bi is read-only) keeps the previous timestamp. */
    CHECK(ioc.processRecord("TS:BI"));
    const TimeStamp biStamp = stampOf(ioc, "TS:BI");
    CHECK(same(biStamp, g_fixed));
    g_fixed = TimeStamp(1700000200, 0);
    PVValue biPut;
    biPut.setInt32("value.index", 1);
    CHECK(!ioc.put("TS:BI", biPut));
    CHECK(same(stampOf(ioc, "TS:BI"), biStamp));

    /* No valid time (e.g. FreeRTOS clock not set): keep the old stamp,
     * processing itself still succeeds. */
    g_providerValid = false;
    const TimeStamp aiStamp = stampOf(ioc, "TS:AI");
    CHECK(ioc.processRecord("TS:AI"));
    CHECK(same(stampOf(ioc, "TS:AI"), aiStamp));
    g_providerValid = true;

    /* Back to the real clock. */
    pva::osal::setTimeProvider(0, 0);
    const std::time_t before = std::time(0);
    CHECK(ioc.processRecord("TS:AI"));
    const TimeStamp real = stampOf(ioc, "TS:AI");
    CHECK(real.secondsPastEpoch >= before && real.secondsPastEpoch <= std::time(0));

    /* Unsupported TSE values are rejected at load. */
    const char* bad[] = { "-1", "1", "abc", "" };
    for(size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i)
    {
        DBRecordDef d = record("ai", "TS:BAD");
        d.fields["TSE"] = bad[i];
        PARASRecordInstance instance;
        CHECK(!ioc.initializeRecord(d, instance));
    }
}

/** @brief Checks: process at init. */
void testProcessAtInit()
{
    /* PINI YES records are processed when the IOC starts, not at load.
     * The FreeRTOS case: no clock at load time, the clock is set once the
     * network is up, then the IOC starts and PINI records get that time. */
    int calls = 0;
    g_providerValid = false;                          /* no time at load */
    pva::osal::setTimeProvider(&fixedProvider, &calls);

    PVDatabase database;
    PARASIOC ioc(database);
    std::vector<DBRecordDef> defs;

    DBRecordDef pini = record("ai", "PINI:AI");
    pini.fields["PINI"] = "YES";
    pini.fields["VAL"] = "12.5";
    pini.fields["HIHI"] = "10.0";
    pini.fields["HHSV"] = "MAJOR";
    pini.fields["FLNK"] = "PINI:TARGET";    /* forward link runs at init too */
    defs.push_back(pini);

    defs.push_back(record("ai", "PINI:TARGET"));   /* passive, reached by FLNK */
    defs.push_back(record("ai", "PINI:PASSIVE"));  /* passive, no PINI */

    DBRecordDef off = record("ai", "PINI:OFF");
    off.fields["PINI"] = "NO";
    defs.push_back(off);

    DBRecordDef one = record("bi", "PINI:BI");
    one.fields["PINI"] = " 1 ";
    defs.push_back(one);

    CHECK(ioc.loadRecords(defs));

    /* Loaded but not started: nothing processed yet. */
    CHECK(same(stampOf(ioc, "PINI:AI"), TimeStamp()));
    PVSnapshot snap;
    CHECK(ioc.get("PINI:AI", snap));
    CHECK(snap.value.find("alarm.message")->stringValue == "UDF");

    /* Clock becomes available (SNTP / RTC / timing system), then start. */
    g_fixed = TimeStamp(1700001000, 42);
    g_providerValid = true;
    CHECK(ioc.startScanner());

    CHECK(same(stampOf(ioc, "PINI:AI"), g_fixed));
    CHECK(same(stampOf(ioc, "PINI:TARGET"), g_fixed));
    CHECK(same(stampOf(ioc, "PINI:BI"), g_fixed));
    CHECK(same(stampOf(ioc, "PINI:PASSIVE"), TimeStamp()));
    CHECK(same(stampOf(ioc, "PINI:OFF"), TimeStamp()));
    CHECK(ioc.get("PINI:AI", snap));
    CHECK(snap.value.find("alarm.message")->stringValue == "HIHI");
    CHECK(snap.value.find("alarm.severity")->int32Value == 2);
    ioc.stopScanner();

    /* PINI runs once per record, however often the IOC is started. */
    g_fixed = TimeStamp(1700002000, 0);
    CHECK(ioc.startScanner());
    ioc.processAtInit();
    CHECK(same(stampOf(ioc, "PINI:AI"), TimeStamp(1700001000, 42)));
    ioc.stopScanner();

    pva::osal::setTimeProvider(0, 0);

    /* Unsupported PINI values are rejected at load. */
    const char* bad[] = { "RUN", "RUNNING", "PAUSE", "PAUSED", "yes", "2" };
    for(size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i)
    {
        DBRecordDef d = record("ai", "PINI:BAD");
        d.fields["PINI"] = bad[i];
        PARASRecordInstance instance;
        CHECK(!ioc.initializeRecord(d, instance));
    }
}

} // namespace

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    testOsalClock();
    testIoc();
    testProcessAtInit();
    std::puts("TimeStampTest: PASS (OSAL clock, provider, process/PUT stamping, "
              "rollback, TSE 0/-2, no-time fallback, PINI)");
    return 0;
}
