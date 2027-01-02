// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file RecordConvertTest.cpp
 * @brief ai/ao conversion (RecordConvert.h) and multi-bit binary helpers
 *        (MbbRecordSupport.h), checked against the EPICS aiRecord / aoRecord /
 *        mbbiRecord formulas.
 */
#include "RecordConvert.h"
#include "MbbRecordSupport.h"
#include "AlarmStatus.h"

#include <cmath>
#include <cstdio>

using namespace paras;

static int failures = 0;
#define CHECK(cond) do { if(!(cond)) { ++failures; \
    std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while(0)

/** @brief True when `a` and `b` are equal within rounding. */
static bool near(double a, double b) { return std::fabs(a - b) < 1e-9; }

/** @brief Checks: ai conversion. */
static void testAiConversion()
{
    PVRecord r;
    CHECK(near(rawToEngineering(r, 42), 42));                    // defaults: identity
    r.fields["LINR"] = "SLOPE"; r.fields["ESLO"] = "0.01"; r.fields["EOFF"] = "-10";
    CHECK(near(rawToEngineering(r, 2048), 10.48));
    r.fields["LINR"] = "LINEAR";
    CHECK(near(rawToEngineering(r, 2048), 10.48));               // LINEAR uses ESLO/EOFF as given
    r.fields["LINR"] = "NO CONVERSION";
    CHECK(near(rawToEngineering(r, 2048), 2048));                // ESLO/EOFF not applied
    r.fields["ROFF"] = "5"; r.fields["ASLO"] = "2"; r.fields["AOFF"] = "1";
    CHECK(near(rawToEngineering(r, 100), 211));                  // (100+5)*2+1
    r.fields["LINR"] = "1";                                      // menu index form
    CHECK(near(rawToEngineering(r, 100), 211 * 0.01 - 10));
}

/** @brief Checks: ao conversion. */
static void testAoConversion()
{
    PVRecord r;
    r.fields["LINR"] = "SLOPE"; r.fields["ESLO"] = "0.01"; r.fields["EOFF"] = "-10";
    CHECK(engineeringToRaw(r, 2.5) == 1250);
    CHECK(engineeringToRaw(r, -10.004) == 0);                    // rounds -0.4 to 0
    CHECK(engineeringToRaw(r, -10.006) == -1);                   // rounds -0.6 to -1
    r.fields["ROFF"] = "100"; r.fields["ASLO"] = "2"; r.fields["AOFF"] = "4";
    CHECK(engineeringToRaw(r, 2.5) == (1250 - 4) / 2 - 100);    // 523
    r.fields["ESLO"] = "0";
    CHECK(engineeringToRaw(r, 2.5) == -2 - 100);                 // ESLO 0: value 0, then (0-4)/2
    // round trip
    PVRecord q;
    q.fields["LINR"] = "SLOPE"; q.fields["ESLO"] = "0.5"; q.fields["EOFF"] = "3";
    q.fields["ASLO"] = "4"; q.fields["AOFF"] = "-2"; q.fields["ROFF"] = "7";
    CHECK(near(rawToEngineering(q, engineeringToRaw(q, 102.0)), 102.0));   // a whole raw count
    CHECK(near(rawToEngineering(q, engineeringToRaw(q, 101.0)), 102.0));   // 1 raw = 2 units: rounds
}

/** @brief Checks: clamp. */
static void testClamp()
{
    PVRecord r;
    CHECK(clampDrive(r, 99) == 99);                              // no DRVH/DRVL
    r.fields["DRVH"] = "5"; r.fields["DRVL"] = "-5";
    CHECK(clampDrive(r, 9) == 5 && clampDrive(r, -9) == -5 && clampDrive(r, 1) == 1);
    r.fields["DRVH"] = "-5"; r.fields["DRVL"] = "5";             // DRVH <= DRVL: no clamp
    CHECK(clampDrive(r, 9) == 9);
}

/** @brief Checks: mbb. */
static void testMbb()
{
    PVRecord r;
    CHECK(mbbMask(r) == 0xFFFFFFFFu);
    r.fields["NOBT"] = "2"; r.fields["SHFT"] = "4";
    CHECK(mbbMask(r) == 0x30u);
    r.fields["MASK"] = "0xF0";
    CHECK(mbbMask(r) == 0xF0u);                                  // MASK wins over NOBT
    r.fields["MASK"] = "0";
    CHECK(mbbMask(r) == 0x30u);                                  // MASK 0 = not set (EPICS): from NOBT
    r.fields["MASK"] = "0x0";
    CHECK(mbbMask(r) == 0x30u);
    /* Bit 31 from a signed 32-bit value (mbboDirect B1F, RVAL): the
     * double -> uint32_t cast lost it on AArch64. */
    CHECK(bitsOf(-2147483648.0) == 0x80000000u && bitsOf(2147483648.0) == 0x80000000u);
    CHECK(bitsOf(-1.0) == 0xFFFFFFFFu && bitsOf(4294967295.0) == 0xFFFFFFFFu);
    CHECK(bitsOf(std::nan("")) == 0u && bitsOf(1e300) == 0u);
    CHECK(!mbbStateValuesDefined(r));
    r.fields["ONVL"] = "1"; r.fields["THVL"] = "3"; r.fields["THSV"] = "MAJOR";
    CHECK(mbbStateValuesDefined(r));
    CHECK(mbbStateFromRaw(r, 3) == 3 && mbbStateFromRaw(r, 1) == 1);
    CHECK(mbbStateFromRaw(r, 0) == 0);                           // ZRVL defaults to 0
    CHECK(mbbStateFromRaw(r, 9) == -1);
    CHECK(mbbStateSeverity(r, 3) == 2 && mbbStateSeverity(r, 1) == 0);
    CHECK(mbbStateValue(r, 3) == 3 && mbbStateValue(r, 16) == 0);
}

/** @brief Checks: PVA alarm status. */
static void testPvaAlarmStatus()
{
    /* QSRV mapping of EPICS alarm conditions to the PVA alarm status. */
    const char* device[] = { "READ", "WRITE", "HIHI", "HIGH", "LOLO", "LOW", "STATE", "COS", "HWLIMIT" };
    const char* driver[] = { "COMM", "TIMEOUT", "UDF" };
    const char* record[] = { "CALC", "SCAN", "LINK", "SOFT", "BAD_SUB" };
    const char* undefined[] = { "DISABLE", "SIMM", "READ_ACCESS", "WRITE_ACCESS", "???" };
    for(int i = 0; i < 9; ++i) CHECK(pvaAlarmStatus(device[i]) == 1);
    for(int i = 0; i < 3; ++i) CHECK(pvaAlarmStatus(driver[i]) == 2);
    for(int i = 0; i < 5; ++i) CHECK(pvaAlarmStatus(record[i]) == 3);
    for(int i = 0; i < 5; ++i) CHECK(pvaAlarmStatus(undefined[i]) == 6);
    CHECK(pvaAlarmStatus("NO_ALARM") == 0 && pvaAlarmStatus("") == 0);
}

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    testPvaAlarmStatus();
    testAiConversion();
    testAoConversion();
    testClamp();
    testMbb();
    if(failures)
    {
        std::printf("RecordConvertTest: FAIL (%d)\n", failures);
        return 1;
    }
    std::printf("RecordConvertTest: PASS (ai/ao LINR, ESLO/EOFF, ASLO/AOFF, ROFF, rounding, DRVH/DRVL, mbb mask/states, PVA alarm status)\n");
    return 0;
}
