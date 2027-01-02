// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file IocDatabaseTest.cpp
 * @brief Full example database, record write paths, and the IOC shell commands.
 *
 * Before this test no regression test loaded tests/db/paras_all_records.db as a
 * whole, so waveform records (factory, WaveformRecordSupport, soft device),
 * ao/longout writes and every IOC shell command (Shell/IOCCommands.cpp) ran
 * in no test at all.
 *
 *  1. Load every record in tests/db/paras_all_records.db through PARASIOC.
 *  2. Writes through PARASIOC::put(), the path every PVA PUT takes:
 *     waveform within NELM, beyond NELM (rejected, rolled back), wrong
 *     value type (rejected); ao and longout; timestamps on success.
 *  3. Every shell command registered by registerIOCCommands(), with its
 *     usage and not-found error paths.
 */
#include "CommandRegistry.h"
#include "DBParser.h"
#include "DeviceSupportDBD.h"
#include "IOCCommands.h"
#include "PARASIOC.h"
#include "PARASRegisterRecordDeviceDriver.h"
#include "PVDatabase.h"
#include "PVRecord.h"
#include "paras_config.h"

#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <sstream>
#include <string>
#include <vector>

#define CHECK(cond) do { if(!(cond)) { \
    std::printf("IocDatabaseTest FAILED %s:%d: %s\n", __FILE__, __LINE__, #cond); \
    std::exit(1); } } while(0)

namespace {

const char* const ALL_RECORDS[] = {
    "TEST:AI", "TEST:AI2", "TEST:AI3", "TEST:AO", "TEST:LONGIN", "TEST:LONGOUT",
    "TEST:BI", "TEST:BO", "TEST:WAVEFORM", "TEST:ARRAY", "TEST:ARRAYGEN",
    "TEST:STRUCT", "TEST:NESTED", "TEST:READING", "CAM1:TEST:SIM", "CAM1:IMAGE",
    "CAM1:IMAGE:SOFT", "CAM1:IMAGE:U8", "CAM1:PROFILE:DOUBLE",
};

/** @brief True when `text` contains `part`. */
bool contains(const std::string& text, const std::string& part)
{
    return text.find(part) != std::string::npos;
}

/** @brief The waveform of record `name`. */
std::vector<double> waveformOf(PARASIOC& ioc, const std::string& name)
{
    PVSnapshot snap;
    CHECK(ioc.get(name, snap));
    const PVValue::Node* v = snap.value.find("value");
    CHECK(v != 0 && v->kind == PVValue::Kind::DoubleArray);
    return v->doubleArrayValue;
}

/** @brief The time stamp seconds of record `name`. */
int64_t secondsOf(PARASIOC& ioc, const std::string& name)
{
    PVSnapshot snap;
    CHECK(ioc.get(name, snap));
    const PVValue::Node* s = snap.value.find("timeStamp.secondsPastEpoch");
    return s ? s->int64Value : -1;
}

/**
 * @brief Runs shell commands through the registry and captures their output.
 */
struct Shell
{
    paras::shell::CommandRegistry registry;
    std::string output;

    /** @brief Run the command `args` and return what it printed. */
    int run(const std::string& line)
    {
        std::vector<std::string> args;
        std::istringstream in(line);
        std::string word;
        while(in >> word)
            args.push_back(word);
        const paras::shell::CommandInfo* command = registry.find(args[0]);
        CHECK(command != 0);
        output.clear();
        paras::shell::CommandContext context;
        context.write = [this](const std::string& text) { output += text; };
        return command->handler(args, context);
    }
};

/** @brief Load `defs` into `ioc`. */
void loadDatabase(PARASIOC& ioc, std::vector<DBRecordDef>& defs)
{
    DBParser parser;
    CHECK(parser.parseFile("tests/db/paras_all_records.db", defs));

#if PARAS_SCANNER
    /* One Event record so postEvent has a listener. */
    DBRecordDef event;
    event.type = "ai";
    event.name = "TEST:EVENT";
    event.fields["DTYP"] = "Soft Channel";
    event.fields["SCAN"] = "Event";
    event.fields["EVNT"] = "coverage";
    defs.push_back(event);
#endif

    CHECK(ioc.loadRecords(defs));
    for(size_t i = 0; i < sizeof(ALL_RECORDS) / sizeof(ALL_RECORDS[0]); ++i)
        CHECK(ioc.findRecord(ALL_RECORDS[i]) != 0);
}

/** @brief Checks: record writes. */
void testRecordWrites(PARASIOC& ioc)
{
    /* Waveform within NELM (8): accepted, stored, timestamped. */
    const std::time_t before = std::time(0);
    std::vector<double> eight;
    for(int i = 0; i < 8; ++i)
        eight.push_back(0.5 * i - 1.0);
    PVValue put;
    CHECK(put.setDoubleArray("value", eight));
    CHECK(ioc.put("TEST:WAVEFORM", put));
    CHECK(waveformOf(ioc, "TEST:WAVEFORM") == eight);
    CHECK(secondsOf(ioc, "TEST:WAVEFORM") >= before);

    /* Shorter than NELM is fine (NORD < NELM). */
    std::vector<double> three(eight.begin(), eight.begin() + 3);
    PVValue shorter;
    CHECK(shorter.setDoubleArray("value", three));
    CHECK(ioc.put("TEST:WAVEFORM", shorter));
    CHECK(waveformOf(ioc, "TEST:WAVEFORM") == three);

    /* Beyond NELM: rejected, previous value kept. */
    std::vector<double> nine(9, 7.0);
    PVValue tooLong;
    CHECK(tooLong.setDoubleArray("value", nine));
    CHECK(!ioc.put("TEST:WAVEFORM", tooLong));
    CHECK(waveformOf(ioc, "TEST:WAVEFORM") == three);

    /* NELM 4 record: the limit is per record. */
    std::vector<double> five(5, 1.0);
    PVValue five4;
    CHECK(five4.setDoubleArray("value", five));
    CHECK(!ioc.put("TEST:ARRAY", five4));
    std::vector<double> four(4, 2.0);
    PVValue four4;
    CHECK(four4.setDoubleArray("value", four));
    CHECK(ioc.put("TEST:ARRAY", four4));

    /* Scalar written to a waveform value: rejected, value kept. */
    PVValue scalar;
    CHECK(scalar.setFloat64("value", 1.0));
    CHECK(!ioc.put("TEST:WAVEFORM", scalar));
    CHECK(waveformOf(ioc, "TEST:WAVEFORM") == three);

    /* ao and longout through OutputRecordSupport + soft output device. */
    PVValue ao;
    CHECK(ao.setFloat64("value", 3.25));
    CHECK(ioc.put("TEST:AO", ao));
    PVSnapshot snap;
    CHECK(ioc.get("TEST:AO", snap));
    CHECK(snap.value.find("value")->float64Value == 3.25);
    CHECK(secondsOf(ioc, "TEST:AO") >= before);

    PVValue lo;
    CHECK(lo.setInt32("value", -42));
    CHECK(ioc.put("TEST:LONGOUT", lo));
    CHECK(ioc.get("TEST:LONGOUT", snap));
    CHECK(snap.value.find("value")->int32Value == -42);

    /* Unknown record. */
    CHECK(!ioc.put("NO:SUCH:PV", ao));
}

/**
 * @brief structure / structureArray records carry alarm_t and timeStamp.
 *
 * With PINI YES they are processed at IOC start: UDF cleared, time stamped.
 */
void testStructureMetadata(PARASIOC& ioc)
{
    const char* names[] = { "TEST:STRUCT", "TEST:NESTED", "TEST:READING" };
    for(size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
    {
        PVSnapshot snap;
        CHECK(ioc.get(names[i], snap));
        CHECK(snap.type->find("alarm.severity") != 0);
        CHECK(snap.type->find("alarm.message") != 0);
        CHECK(snap.type->find("timeStamp.secondsPastEpoch") != 0);
        CHECK(snap.type->find("timeStamp.userTag") != 0);
        /* Before start: never processed. */
        CHECK(snap.value.find("alarm.message")->stringValue == "UDF");
        CHECK(snap.value.find("timeStamp.secondsPastEpoch")->int64Value == 0);
    }

    const std::time_t before = std::time(0);
    CHECK(ioc.startScanner());
    for(size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
    {
        PVSnapshot snap;
        CHECK(ioc.get(names[i], snap));
        CHECK(snap.value.find("alarm.message")->stringValue == "NO_ALARM");
        CHECK(snap.value.find("alarm.status")->int32Value == 0);
        CHECK(snap.value.find("timeStamp.secondsPastEpoch")->int64Value >= before);
    }
    /* User fields are untouched. */
    PVSnapshot nested;
    CHECK(ioc.get("TEST:NESTED", nested));
    CHECK(nested.value.find("reading.value")->float64Value == 2.5);
    ioc.stopScanner();

    /* A structure that defines its own "alarm" keeps it; only timeStamp is
     * added, and the user's alarm field is never treated as UDF. */
    DBRecordDef own;
    own.type = "structure";
    own.name = "TEST:OWNALARM";
    own.fields["DTYP"] = "Soft Channel";
    own.fields["alarm"] = "user text";
    own.fieldTypes["alarm"] = "string";
    PARASRecordInstance instance;
    CHECK(ioc.initializeRecord(own, instance));
    const TypeDef::Field* alarm = instance.record.type.find("alarm");
    CHECK(alarm != 0 && alarm->type == PVATypeCode::String);
    CHECK(instance.record.value.find("alarm")->stringValue == "user text");
    CHECK(instance.record.type.find("timeStamp.secondsPastEpoch") != 0);
}

/** @brief Checks: shell. */
void testShell(PARASIOC& ioc, size_t recordCount)
{
    Shell sh;
    paras::shell::registerIOCCommands(sh.registry, ioc);
    const std::string total = std::to_string(recordCount);

    CHECK(sh.run("pvlist") == 0 && contains(sh.output, "TEST:WAVEFORM\n") &&
          contains(sh.output, "Total: " + total + " PV(s)"));
    CHECK(sh.run("pvlist extra") == 1 && contains(sh.output, "Usage: pvlist"));

    CHECK(sh.run("dbl") == 0 && contains(sh.output, "Total: " + total + " record(s)"));
    CHECK(sh.run("dbl extra") == 1 && contains(sh.output, "Usage: dbl"));

    /* pvinfo: NTScalar, structure array, NDArray, enum, waveform, missing. */
    const char* infoNames[] = { "TEST:AI", "TEST:READING", "CAM1:IMAGE", "TEST:BO",
                                "TEST:WAVEFORM", "TEST:NESTED" };
    for(size_t i = 0; i < sizeof(infoNames) / sizeof(infoNames[0]); ++i)
    {
        CHECK(sh.run(std::string("pvinfo ") + infoNames[i]) == 0);
        CHECK(contains(sh.output, infoNames[i]));
    }
    CHECK(sh.run("pvinfo TEST:AI") == 0 && contains(sh.output, "timeStamp.secondsPastEpoch"));
    CHECK(sh.run("pvinfo NO:SUCH:PV") == 1);
    CHECK(sh.run("pvinfo") == 1 && contains(sh.output, "Usage: pvinfo"));

    /* dbpr prints every value kind: double, int, enum choices, arrays,
     * structures and structure arrays. */
    CHECK(sh.run("dbpr TEST:BO") == 0 && contains(sh.output, "value.choices"));
    CHECK(sh.run("dbpr TEST:WAVEFORM") == 0 && contains(sh.output, "{3}["));
    CHECK(sh.run("dbpr TEST:READING") == 0);
    CHECK(sh.run("dbpr") == 0 && contains(sh.output, "TEST:NESTED"));
    CHECK(sh.run("dbpr NO:SUCH:PV") == 1 && contains(sh.output, "PV not found"));
    CHECK(sh.run("dbpr a b") == 1 && contains(sh.output, "Usage: dbpr"));

    CHECK(sh.run("dbgf TEST:AO.value") == 0 && contains(sh.output, "TEST:AO.value = 3.25"));
    CHECK(sh.run("dbgf TEST:BO.value.choices") == 0 && contains(sh.output, "{2}["));
    CHECK(sh.run("dbgf TEST:LONGOUT.value") == 0 && contains(sh.output, "-42"));
    CHECK(sh.run("dbgf TEST:AI.alarm") == 0 && contains(sh.output, "severity="));
    CHECK(sh.run("dbgf TEST:READING.positions") == 0 && contains(sh.output, "{2}["));
    CHECK(sh.run("dbgf TEST:AI.no.such.field") == 1 && contains(sh.output, "Field not found"));
    CHECK(sh.run("dbgf NO:SUCH.value") == 1 && contains(sh.output, "PV not found"));
    CHECK(sh.run("dbgf TEST:AI") == 1 && contains(sh.output, "pv-name.field"));
    CHECK(sh.run("dbgf") == 1 && contains(sh.output, "Usage: dbgf"));

    CHECK(sh.run("dbgrep CAM1") == 0 && contains(sh.output, "Matches: 5"));
    CHECK(sh.run("dbgrep nothing-matches") == 0 && contains(sh.output, "Matches: 0"));
    CHECK(sh.run("dbgrep") == 1 && contains(sh.output, "Usage: dbgrep"));

    CHECK(sh.run("dbtr TEST:AI") == 0 && contains(sh.output, "Processed"));
    CHECK(sh.run("dbtr NO:SUCH:PV") == 1 && contains(sh.output, "Record not found"));
    CHECK(sh.run("dbtr") == 1 && contains(sh.output, "Usage: dbtr"));

    /* Clock commands (Linux: the OS owns the clock). */
    CHECK(sh.run("timeShow") == 0 && contains(sh.output, " UTC") &&
          contains(sh.output, "secondsPastEpoch="));
    CHECK(sh.run("timeShow x") == 1 && contains(sh.output, "Usage: timeShow"));
    CHECK(sh.run("timeSet 1700000000") == 1 && contains(sh.output, "managed by the operating system"));
    CHECK(sh.run("timeSet 1700000000 5") == 1 && contains(sh.output, "managed by the operating system"));
    CHECK(sh.run("timeSet -5") == 1 && contains(sh.output, "non-negative"));
    CHECK(sh.run("timeSet 12x") == 1 && contains(sh.output, "non-negative"));
    CHECK(sh.run("timeSet 1 1000000000") == 1 && contains(sh.output, "0..999999999"));
    CHECK(sh.run("timeSet") == 1 && contains(sh.output, "Usage: timeSet"));

#if PARAS_SCANNER
    CHECK(sh.run("postEvent coverage") == 0 && contains(sh.output, "Event posted"));
#endif
    CHECK(sh.run("postEvent nobody-listens") == 1 && contains(sh.output, "No records listen"));
    CHECK(sh.run("postEvent") == 1 && contains(sh.output, "Usage: postEvent"));
}

} // namespace

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    CHECK(PARAS_registerRecordDeviceDriver());
    CHECK(PARAS_loadDeviceSupportDBD(PARAS_DEFAULT_DBD));

    PVDatabase database;
    PARASIOC ioc(database);
    std::vector<DBRecordDef> defs;
    loadDatabase(ioc, defs);

    testRecordWrites(ioc);
    testStructureMetadata(ioc);
    testShell(ioc, defs.size());

    std::printf("IocDatabaseTest: PASS (%u records from paras_all_records.db, "
                "waveform/ao/longout writes, all IOC shell commands)\n",
                static_cast<unsigned>(defs.size()));
    return 0;
}
