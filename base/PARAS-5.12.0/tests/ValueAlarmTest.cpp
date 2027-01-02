// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ValueAlarmTest.cpp
 * @brief Value-alarm evaluation (RecordSupport/ValueAlarmSupport.h).
 *
 * Part 1 drives paras::evaluateValueAlarm() directly on NTScalar records
 * built by PVRecordFactory, covering priority order and hysteresis.
 * Part 2 loads the real DBD and tests/db/paras_all_records.db and repeats the
 * -1.0 check through PARASIOC::put(), the path a PVA PUT takes
 * (write -> process -> alarm evaluation).
 *
 * Limits used (as TEST:AI): LOLO 0 MAJOR, LOW 2 MINOR, HIGH 8 MINOR,
 * HIHI 10 MAJOR, HYST 0.2.
 */
#include "DBParser.h"
#include "DeviceSupportDBD.h"
#include "PARASIOC.h"
#include "PARASRegisterRecordDeviceDriver.h"
#include "PVDatabase.h"
#include "PVRecord.h"
#include "PVRecordFactory.h"
#include "ValueAlarmSupport.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

int failures = 0;

/** @brief An alarm: severity, status and message. */
struct Alarm { int severity; int status; std::string message; };

Alarm alarmOf(const PVValue& v)
{
    Alarm a;
    a.severity = v.find("alarm.severity")->int32Value;
    a.status = v.find("alarm.status")->int32Value;
    a.message = v.find("alarm.message")->stringValue;
    return a;
}

/** @brief Check the alarm got for `value` against the one expected. */
void expect(const char* what, double value, const Alarm& got,
            int severity, int status, const char* message)
{
    const bool ok = got.severity == severity && got.status == status &&
                    got.message == message;
    std::printf("  %-44s value=%6.2f -> severity=%d status=%d message=%-8s %s\n",
                what, value, got.severity, got.status, got.message.c_str(),
                ok ? "ok" : "FAIL");
    if(!ok)
    {
        std::printf("    expected severity=%d status=%d message=%s\n",
                    severity, status, message);
        ++failures;
    }
}

/** @brief An ai definition with limit alarms. */
DBRecordDef aiDef(const std::string& name)
{
    DBRecordDef def;
    def.type = "ai";
    def.name = name;
    def.fields["DTYP"] = "Soft Channel";
    def.fields["VAL"] = "5.0";
    def.fields["LOLO"] = "0.0";
    def.fields["LOW"] = "2.0";
    def.fields["HIGH"] = "8.0";
    def.fields["HIHI"] = "10.0";
    def.fields["LLSV"] = "MAJOR";
    def.fields["LSV"] = "MINOR";
    def.fields["HSV"] = "MINOR";
    def.fields["HHSV"] = "MAJOR";
    def.fields["HYST"] = "0.2";
    return def;
}

/**
 * @brief Feed a sequence of values to one record; each step checks the result.
 */
struct Step { double value; int severity; int status; const char* message; const char* what; };

/**
 * @brief Process the record through a sequence of values, checking the alarm at
 *        each.
 */
void runSequence(const char* title, const DBRecordDef& def,
                 const Step* steps, size_t count)
{
    std::printf("%s\n", title);
    PVRecord record;
    if(!PVRecordFactory::create(def, record))
    {
        std::printf("  FAIL: factory\n");
        ++failures;
        return;
    }
    for(size_t i = 0; i < count; ++i)
    {
        record.value.setFloat64("value", steps[i].value);
        paras::evaluateValueAlarm(record);
        expect(steps[i].what, steps[i].value, alarmOf(record.value),
               steps[i].severity, steps[i].status, steps[i].message);
    }
}

/** @brief Checks: unit. */
void unitTests()
{
    const DBRecordDef def = aiDef("UNIT:AI");

    /* Fresh evaluation, priority order. */
    const Step fresh[] = {
        { 5.0,  0, 0, "NO_ALARM", "normal" },
        { 10.0, 2, 1, "HIHI",     "at HIHI limit" },
    };
    runSequence("Fresh conditions", def, fresh, 2);
    const Step fresh2[] = { { 8.0, 1, 1, "HIGH", "at HIGH limit" } };
    runSequence("", def, fresh2, 1);
    const Step fresh3[] = { { 2.0, 1, 1, "LOW", "at LOW limit" } };
    runSequence("", def, fresh3, 1);
    const Step fresh4[] = { { 0.0, 2, 1, "LOLO", "at LOLO limit" } };
    runSequence("", def, fresh4, 1);
    const Step fresh5[] = { { -1.0, 2, 1, "LOLO", "-1.0 from NO_ALARM" } };
    runSequence("", def, fresh5, 1);

    /* A less severe active alarm must not hide a more severe condition. */
    const Step escalateLow[] = {
        { 1.0,  1, 1, "LOW",  "enter LOW" },
        { -1.0, 2, 1, "LOLO", "-1.0 while LOW active (the reported bug)" },
    };
    runSequence("Escalation over an active, less severe alarm", def, escalateLow, 2);
    const Step escalateHigh[] = {
        { 9.0,  1, 1, "HIGH", "enter HIGH" },
        { 11.0, 2, 1, "HIHI", "11.0 while HIGH active" },
    };
    runSequence("", def, escalateHigh, 2);
    const Step jump[] = {
        { 9.0,  1, 1, "HIGH", "enter HIGH" },
        { -1.0, 2, 1, "LOLO", "jump from HIGH to below LOLO" },
        { 12.0, 2, 1, "HIHI", "jump from LOLO to above HIHI" },
    };
    runSequence("", def, jump, 3);

    /* LOLO hysteresis: stays until value rises above LOLO + HYST = 0.2. */
    const Step loloHyst[] = {
        { -1.0, 2, 1, "LOLO", "enter LOLO" },
        { 0.1,  2, 1, "LOLO", "above LOLO, inside hysteresis" },
        { 0.2,  2, 1, "LOLO", "exactly at clearing boundary" },
        { 0.21, 1, 1, "LOW",  "above boundary: drops to LOW" },
        { 2.1,  1, 1, "LOW",  "above LOW, inside hysteresis" },
        { 2.3,  0, 0, "NO_ALARM", "above LOW + HYST: clear" },
    };
    runSequence("LOLO / LOW hysteresis", def, loloHyst, 6);

    /* HIHI hysteresis: stays until value falls below HIHI - HYST = 9.8. */
    const Step hihiHyst[] = {
        { 10.5, 2, 1, "HIHI", "enter HIHI" },
        { 9.9,  2, 1, "HIHI", "below HIHI, inside hysteresis" },
        { 9.8,  2, 1, "HIHI", "exactly at clearing boundary" },
        { 9.79, 1, 1, "HIGH", "below boundary: drops to HIGH" },
        { 7.9,  1, 1, "HIGH", "below HIGH, inside hysteresis" },
        { 7.7,  0, 0, "NO_ALARM", "below HIGH - HYST: clear" },
    };
    runSequence("HIHI / HIGH hysteresis", def, hihiHyst, 6);

    /* Hysteresis does not create alarms on entry. */
    const Step noEntry[] = {
        { 5.0,  0, 0, "NO_ALARM", "normal" },
        { 2.1,  0, 0, "NO_ALARM", "inside LOW band, not previously LOW" },
        { 0.1,  1, 1, "LOW",      "inside LOLO band, not previously LOLO" },
    };
    runSequence("No hysteresis on entry", def, noEntry, 3);

    /* Unset limit (NaN) or NO_ALARM severity disables that level. */
    DBRecordDef partial = aiDef("UNIT:PARTIAL");
    partial.fields.erase("LOLO");
    partial.fields["HHSV"] = "NO_ALARM";
    const Step disabled[] = {
        { -5.0, 1, 1, "LOW",  "no LOLO limit: LOW applies" },
        { 50.0, 1, 1, "HIGH", "HHSV=NO_ALARM: HIGH applies" },
    };
    runSequence("Disabled levels", partial, disabled, 2);

    /* valueAlarm inactive leaves alarm untouched. */
    std::printf("Inactive valueAlarm\n");
    {
        DBRecordDef none = aiDef("UNIT:NONE");
        none.fields.erase("LOLO"); none.fields.erase("LOW");
        none.fields.erase("HIGH"); none.fields.erase("HIHI");
        PVRecord record;
        PVRecordFactory::create(none, record);
        record.value.setFloat64("value", -100.0);
        const int sev = paras::evaluateValueAlarm(record);
        const Alarm a = alarmOf(record.value);
        std::printf("  returns %d, alarm unchanged (%s) %s\n", sev, a.message.c_str(),
                    sev == 0 && a.message == "UDF" ? "ok" : "FAIL");
        if(!(sev == 0 && a.message == "UDF")) ++failures;
    }

    /* Non-finite value: rejected, alarm untouched. */
    std::printf("Non-finite value\n");
    {
        PVRecord record;
        PVRecordFactory::create(def, record);
        record.value.setFloat64("value", std::nan(""));
        const int sev = paras::evaluateValueAlarm(record);
        std::printf("  returns %d %s\n", sev, sev == -1 ? "ok" : "FAIL");
        if(sev != -1) ++failures;
    }
}

/** @brief Checks: IOC. */
void iocTest()
{
    std::printf("IOC PUT path, tests/db/paras_all_records.db TEST:AI\n");
    if(!PARAS_registerRecordDeviceDriver() ||
       !PARAS_loadDeviceSupportDBD(PARAS_DEFAULT_DBD))
    {
        std::printf("  FAIL: DBD\n");
        ++failures;
        return;
    }

    DBParser parser;
    std::vector<DBRecordDef> all;
    if(!parser.parseFile("tests/db/paras_all_records.db", all))
    {
        std::printf("  FAIL: parse db\n");
        ++failures;
        return;
    }
    std::vector<DBRecordDef> defs;
    for(size_t i = 0; i < all.size(); ++i)
        if(all[i].name == "TEST:AI")
            defs.push_back(all[i]);

    PVDatabase database;
    PARASIOC ioc(database);
    if(defs.size() != 1 || !ioc.loadRecords(defs))
    {
        std::printf("  FAIL: load TEST:AI\n");
        ++failures;
        return;
    }

    const double sequence[][4] = {
        /* value, severity, status, (message index) */
        { -1.0, 2, 1, 0 },   /* the requested check (status DEVICE, as QSRV) */
        {  1.0, 1, 1, 1 },   /* LOW */
        { -1.0, 2, 1, 0 },   /* LOW -> LOLO */
    };
    const char* messages[] = { "LOLO", "LOW" };
    for(size_t i = 0; i < 3; ++i)
    {
        PVValue put;
        put.setFloat64("value", sequence[i][0]);
        const bool ok = ioc.put("TEST:AI", put);
        PVSnapshot snap;
        ioc.get("TEST:AI", snap);
        if(!ok) { std::printf("  FAIL: put rejected\n"); ++failures; }
        expect("pvput TEST:AI", sequence[i][0], alarmOf(snap.value),
               int(sequence[i][1]), int(sequence[i][2]),
               messages[int(sequence[i][3])]);
    }
}

} // namespace

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    unitTests();
    iocTest();
    if(failures)
    {
        std::printf("ValueAlarmTest: FAILED (%d)\n", failures);
        return 1;
    }
    std::puts("ValueAlarmTest: PASS (priority order, hysteresis, IOC PUT -1.0 -> LOLO)");
    return 0;
}
