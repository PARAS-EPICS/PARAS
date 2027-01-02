// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file RecordLimitsTest.cpp
 * @brief Display, control and alarm limits built by PVRecordFactory for ai, ao,
 *        longin and longout.
 *
 * Expected values are the ones EPICS 7 softIocPVA (QSRV) reports for the same
 * records (tests/db/limits_test.db), so PVA and CA clients see the same ranges
 * from PARAS as from an EPICS IOC.
 */
#include "PVRecordFactory.h"
#include "DBRecord.h"
#include "PVRecord.h"

#include <cmath>
#include <cstdio>
#include <string>

static int failures = 0;
#define CHECK(cond) do { if(!(cond)) { ++failures; \
    std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while(0)

/** @brief A record definition of `type` and `name`. */
static DBRecordDef def(const char* type, const char* name)
{
    DBRecordDef d;
    d.type = type;
    d.name = name;
    d.fields["DTYP"] = "Soft Channel";
    return d;
}

/** @brief The double at `path`. */
static double f64(const PVRecord& r, const char* path)
{
    const PVValue::Node* n = r.value.find(path);
    return n ? n->float64Value : -12345.0;
}
/** @brief The int32 at `path`. */
static int32_t i32(const PVRecord& r, const char* path)
{
    const PVValue::Node* n = r.value.find(path);
    return n ? n->int32Value : -12345;
}
/** @brief The bool at `path`. */
static bool flag(const PVRecord& r, const char* path)
{
    const PVValue::Node* n = r.value.find(path);
    return n && n->boolValue;
}

/** @brief Checks: ai. */
static void testAi()
{
    DBRecordDef d = def("ai", "LIM:AI");
    d.fields["VAL"] = "42.5";  d.fields["HOPR"] = "100"; d.fields["LOPR"] = "0";
    d.fields["DRVH"] = "7";    // not an ai field in EPICS: must be ignored
    d.fields["HIHI"] = "90";   d.fields["HIGH"] = "80";
    d.fields["LOW"] = "20";    d.fields["LOLO"] = "10";
    d.fields["HHSV"] = "MAJOR"; d.fields["LLSV"] = "MAJOR";
    PVRecord r;
    CHECK(PVRecordFactory::create(d, r));
    CHECK(f64(r, "display.limitLow") == 0 && f64(r, "display.limitHigh") == 100);
    CHECK(f64(r, "control.limitLow") == 0 && f64(r, "control.limitHigh") == 100);
    CHECK(f64(r, "valueAlarm.lowAlarmLimit") == 10 && f64(r, "valueAlarm.highAlarmLimit") == 90);
    CHECK(f64(r, "valueAlarm.lowWarningLimit") == 20 && f64(r, "valueAlarm.highWarningLimit") == 80);
}

/** @brief Checks: ao. */
static void testAo()
{
    DBRecordDef d = def("ao", "LIM:AO");
    d.fields["HOPR"] = "10"; d.fields["LOPR"] = "-10";
    d.fields["DRVH"] = "8";  d.fields["DRVL"] = "-8";
    PVRecord r;
    CHECK(PVRecordFactory::create(d, r));
    CHECK(f64(r, "display.limitLow") == -10 && f64(r, "display.limitHigh") == 10);
    CHECK(f64(r, "control.limitLow") == -8 && f64(r, "control.limitHigh") == 8);

    /* ao without drive limits: EPICS reports control 0..0, not HOPR/LOPR. */
    DBRecordDef e = def("ao", "LIM:AO2");
    e.fields["HOPR"] = "10"; e.fields["LOPR"] = "-10";
    PVRecord q;
    CHECK(PVRecordFactory::create(e, q));
    CHECK(f64(q, "control.limitLow") == 0 && f64(q, "control.limitHigh") == 0);
}

/** @brief Checks: longin. */
static void testLongin()
{
    DBRecordDef d = def("longin", "LIM:LI");
    d.fields["VAL"] = "500";
    d.fields["HOPR"] = "1000"; d.fields["LOPR"] = "0";
    d.fields["HIHI"] = "950";  d.fields["HIGH"] = "900";
    d.fields["LOW"] = "100";   d.fields["LOLO"] = "50";
    d.fields["HHSV"] = "MAJOR"; d.fields["HSV"] = "MINOR";
    d.fields["LSV"] = "MINOR";  d.fields["LLSV"] = "MAJOR";
    d.fields["HYST"] = "2";
    PVRecord r;
    CHECK(PVRecordFactory::create(d, r));
    CHECK(i32(r, "display.limitLow") == 0 && i32(r, "display.limitHigh") == 1000);
    CHECK(i32(r, "control.limitLow") == 0 && i32(r, "control.limitHigh") == 1000);
    CHECK(i32(r, "valueAlarm.lowAlarmLimit") == 50 && i32(r, "valueAlarm.lowWarningLimit") == 100);
    CHECK(i32(r, "valueAlarm.highWarningLimit") == 900 && i32(r, "valueAlarm.highAlarmLimit") == 950);
    CHECK(i32(r, "valueAlarm.highAlarmSeverity") == 2 && i32(r, "valueAlarm.highWarningSeverity") == 1);
    CHECK(f64(r, "valueAlarm.hysteresis") == 2);
    CHECK(flag(r, "valueAlarm.active"));
}

/** @brief Checks: longout. */
static void testLongout()
{
    DBRecordDef d = def("longout", "LIM:LO");
    d.fields["HOPR"] = "200";  d.fields["LOPR"] = "-200";
    d.fields["DRVH"] = "150";  d.fields["DRVL"] = "-150";
    PVRecord r;
    CHECK(PVRecordFactory::create(d, r));
    CHECK(i32(r, "display.limitLow") == -200 && i32(r, "display.limitHigh") == 200);
    CHECK(i32(r, "control.limitLow") == -150 && i32(r, "control.limitHigh") == 150);
    CHECK(i32(r, "valueAlarm.highAlarmLimit") == 0);   // none given
    CHECK(!flag(r, "valueAlarm.active"));
}

/** @brief Checks: defaults and rounding. */
static void testDefaultsAndRounding()
{
    DBRecordDef d = def("ai", "LIM:NONE");
    PVRecord r;
    CHECK(PVRecordFactory::create(d, r));
    CHECK(f64(r, "display.limitLow") == 0 && f64(r, "display.limitHigh") == 0);
    CHECK(f64(r, "control.limitLow") == 0 && f64(r, "control.limitHigh") == 0);
    CHECK(std::isnan(f64(r, "valueAlarm.highAlarmLimit")));

    DBRecordDef e = def("longin", "LIM:ROUND");
    e.fields["HOPR"] = "99.6";  e.fields["LOPR"] = "-3e10";   // round, saturate
    PVRecord q;
    CHECK(PVRecordFactory::create(e, q));
    CHECK(i32(q, "display.limitHigh") == 100);
    CHECK(i32(q, "display.limitLow") == -2147483647 - 1);
}

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    testAi();
    testAo();
    testLongin();
    testLongout();
    testDefaultsAndRounding();
    if(failures)
    {
        std::printf("RecordLimitsTest: FAIL (%d)\n", failures);
        return 1;
    }
    std::printf("RecordLimitsTest: PASS (HOPR/LOPR, DRVH/DRVL, longin/longout alarm limits, defaults)\n");
    return 0;
}
