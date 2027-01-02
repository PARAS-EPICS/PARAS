// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file MonitorDeadbandTest.cpp
 * @brief EPICS monitor semantics in IOC/MonitorDeadband.h: MDEL/ADEL deadbands
 *        (recGblCheckDeadband), alarm events (recGblResetAlarms), and the enum,
 *        string and array record behaviour.
 */
#include "MonitorDeadband.h"

#include <cmath>
#include <cstdio>
#include <limits>

using namespace paras;

static int failures = 0;
#define CHECK(cond) do { if(!(cond)) { ++failures; \
    std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while(0)

static PVValue scalar(double v, int severity = 0, const char* alarm = "NO_ALARM")
{
    PVValue p;
    p.setFloat64("value", v);
    p.setInt32("alarm.severity", severity);
    p.setString("alarm.message", alarm);
    return p;
}

/** @brief Checks: default is on change. */
static void testDefaultIsOnChange()
{
    MonitorState s;
    initMonitorState(s, scalar(7));
    CHECK(updateMonitorState(s, scalar(7), 0, 0) == 0);                 // unchanged: nothing
    CHECK(updateMonitorState(s, scalar(7.5), 0, 0) == (DBE_VALUE | DBE_LOG));
    CHECK(updateMonitorState(s, scalar(7.5), 0, 0) == 0);
}

/** @brief Checks: first processing clears UDF. */
static void testFirstProcessingClearsUdf()
{
    MonitorState s;
    initMonitorState(s, scalar(7, 0, "UDF"));                          // as loaded
    CHECK(updateMonitorState(s, scalar(7), 0, 0) == DBE_ALARM);        // UDF -> NO_ALARM
    CHECK(updateMonitorState(s, scalar(7), 0, 0) == 0);
}

/** @brief Checks: MDEL ADEL. */
static void testMdelAdel()
{
    MonitorState s;
    initMonitorState(s, scalar(0));
    CHECK(updateMonitorState(s, scalar(3), 5, 10) == 0);               // 3 <= 5
    CHECK(updateMonitorState(s, scalar(5), 5, 10) == 0);               // |5-0| = 5, not > 5
    CHECK(updateMonitorState(s, scalar(5.5), 5, 10) == DBE_VALUE);     // MLST -> 5.5
    CHECK(updateMonitorState(s, scalar(9), 5, 10) == 0);               // |9-5.5| = 3.5
    CHECK(updateMonitorState(s, scalar(10.5), 5, 10) == DBE_LOG);      // |10.5-5.5| = 5, |10.5-0| > 10
    CHECK(s.mlst == 5.5 && s.alst == 10.5);
    CHECK(updateMonitorState(s, scalar(11), 5, 10) == DBE_VALUE);      // 5.5 > 5; |11-10.5| <= 10
    CHECK(updateMonitorState(s, scalar(4), 5, 10) == DBE_VALUE);       // |4-11| = 7 > 5; |4-10.5| = 6.5
    CHECK(updateMonitorState(s, scalar(21), 5, 10) == (DBE_VALUE | DBE_LOG));
    CHECK(s.mlst == 21 && s.alst == 21);
}

/** @brief Checks: negative is always. */
static void testNegativeIsAlways()
{
    MonitorState s;
    initMonitorState(s, scalar(1));
    CHECK(updateMonitorState(s, scalar(1), -1, -1) == (DBE_VALUE | DBE_LOG));
    CHECK(updateMonitorState(s, scalar(1), -1, 0) == DBE_VALUE);
}

/** @brief Checks: alarm events. */
static void testAlarmEvents()
{
    MonitorState s;
    initMonitorState(s, scalar(50));
    CHECK(updateMonitorState(s, scalar(95, 2, "HIHI"), 1000, 1000) == DBE_ALARM);
    CHECK(updateMonitorState(s, scalar(96, 2, "HIHI"), 1000, 1000) == 0);
    CHECK(updateMonitorState(s, scalar(96, 1, "HIGH"), 1000, 1000) == DBE_ALARM);   // severity and status
    CHECK(updateMonitorState(s, scalar(96, 1, "LOW"), 1000, 1000) == DBE_ALARM);    // status change alone
}

/** @brief Checks: na n and infinity. */
static void testNaNAndInfinity()
{
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    MonitorState s;
    initMonitorState(s, scalar(1));
    CHECK(updateMonitorState(s, scalar(nan), 1000, 1000) == (DBE_VALUE | DBE_LOG));  // finite -> NaN
    CHECK(updateMonitorState(s, scalar(nan), 1000, 1000) == 0);                      // NaN -> NaN
    CHECK(updateMonitorState(s, scalar(inf), 1000, 1000) == (DBE_VALUE | DBE_LOG));
    CHECK(updateMonitorState(s, scalar(-inf), 1000, 1000) == (DBE_VALUE | DBE_LOG)); // +inf -> -inf
    CHECK(updateMonitorState(s, scalar(-inf), 1000, 1000) == 0);
    CHECK(updateMonitorState(s, scalar(2), 1000, 1000) == (DBE_VALUE | DBE_LOG));    // back to finite
}

/** @brief Checks: long. */
static void testLong()
{
    PVValue a, b;
    a.setInt32("value", 10);
    b.setInt32("value", 12);
    MonitorState s;
    initMonitorState(s, a);
    CHECK(updateMonitorState(s, b, 2, 0) == DBE_LOG);    // |12-10| = 2, not > MDEL 2
}

/** @brief Checks: enum string array. */
static void testEnumStringArray()
{
    PVValue e0, e1;
    e0.setInt32("value.index", 0);
    e0.setStringArray("value.choices", std::vector<std::string>(2, "x"));
    e1 = e0;
    e1.setInt32("value.index", 1);
    MonitorState s;
    initMonitorState(s, e0);
    CHECK(updateMonitorState(s, e0, 99, 99) == 0);                       // MDEL does not apply
    CHECK(updateMonitorState(s, e1, 99, 99) == (DBE_VALUE | DBE_LOG));

    PVValue t1, t2;
    t1.setString("value", "a");
    t2.setString("value", "b");
    MonitorState ts;
    initMonitorState(ts, t1);
    CHECK(updateMonitorState(ts, t1, 0, 0) == 0);
    CHECK(updateMonitorState(ts, t2, 0, 0) == (DBE_VALUE | DBE_LOG));

    PVValue w;
    w.setDoubleArray("value", std::vector<double>(3, 1.0));
    MonitorState ws;
    initMonitorState(ws, w);
    CHECK(updateMonitorState(ws, w, 0, 0) == (DBE_VALUE | DBE_LOG));     // waveform: always
}

/** @brief Checks: uninitialized state initialises itself. */
static void testUninitializedStateInitialisesItself()
{
    MonitorState s;
    CHECK(updateMonitorState(s, scalar(3), 0, 0) == 0 && s.initialized);
}

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    testDefaultIsOnChange();
    testFirstProcessingClearsUdf();
    testMdelAdel();
    testNegativeIsAlways();
    testAlarmEvents();
    testNaNAndInfinity();
    testLong();
    testEnumStringArray();
    testUninitializedStateInitialisesItself();
    if(failures)
    {
        std::printf("MonitorDeadbandTest: FAIL (%d)\n", failures);
        return 1;
    }
    std::printf("MonitorDeadbandTest: PASS (MDEL/ADEL, on-change default, always (<0), alarm, NaN/Inf, enum, string, array)\n");
    return 0;
}
