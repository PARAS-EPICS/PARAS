// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file DeviceSupportDBDTest.cpp
 * @brief DBD-driven device support and CONSTANT input links.
 *
 *  - DBD loading: multiple DTYPs per record type, duplicate and unknown
 *    declarations rejected, all-or-nothing validation.
 *  - CONSTANT INP parsing: decimal only, locale independent, strict.
 *  - Record initialization: INP honoured by ai/longin Soft Channel, rejected
 *    with a diagnostic where the device support would ignore it, and
 *    SCAN/INP/OUT accepted as IOC fields on generic structure records.
 */
#include "PARASRegisterRecordDeviceDriver.h"
#include "DeviceSupportDBD.h"
#include "DeviceSupportRegistry.h"
#include "DeviceImplementationRegistry.h"
#include "ConstantLink.h"
#include "PARASIOC.h"
#include "PVDatabase.h"
#include <cassert>
#include <clocale>
#include <cstdio>

static DBRecordDef makeRecord(const std::string& type, const std::string& name)
{
    DBRecordDef def;
    def.type = type;
    def.name = name;
    def.fields["DTYP"] = "Soft Channel";
    return def;
}

/** @brief Checks: constant parsing. */
static void testConstantParsing()
{
    double d = 0.0;
    assert(paras::parseConstantDouble("10.5", d) && d == 10.5);
    assert(paras::parseConstantDouble("  -2.5e3\t", d) && d == -2500.0);
    assert(paras::parseConstantDouble("+7", d) && d == 7.0);
    assert(!paras::parseConstantDouble("", d));
    assert(!paras::parseConstantDouble("   ", d));
    assert(!paras::parseConstantDouble("0x1A", d));
    assert(!paras::parseConstantDouble("inf", d));
    assert(!paras::parseConstantDouble("nan", d));
    assert(!paras::parseConstantDouble("1e400", d));
    assert(!paras::parseConstantDouble("10.5 V", d));
    assert(!paras::parseConstantDouble("OTHER:PV", d));
    assert(!paras::parseConstantDouble("1.2.3", d));

    int32_t i = 0;
    assert(paras::parseConstantInt32("42", i) && i == 42);
    assert(paras::parseConstantInt32(" -2147483648 ", i) && i == INT32_MIN);
    assert(!paras::parseConstantInt32("2147483648", i));
    assert(!paras::parseConstantInt32("1.5", i));
    assert(!paras::parseConstantInt32("1e3", i));
    assert(!paras::parseConstantInt32("0x10", i));

    /* A decimal-comma locale must not change how "10.5" is read. */
    if(std::setlocale(LC_ALL, "de_DE.UTF-8") != 0)
    {
        assert(paras::parseConstantDouble("10.5", d) && d == 10.5);
        std::setlocale(LC_ALL, "C");
    }
}

/** @brief Checks: dbd loading. */
static void testDbdLoading()
{
    assert(PARAS_loadDeviceSupportDBD("tests/dbd_test_valid.dbd"));
    DeviceSupport* soft = DeviceSupportRegistry::find("ai", "Soft Channel");
    DeviceSupport* test = DeviceSupportRegistry::find("ai", "Test Channel");
    assert(soft != 0 && test != 0);
    assert(soft == DeviceImplementationRegistry::find("devAiSoft"));
    assert(test == DeviceImplementationRegistry::find("devAiTest"));
    assert(soft != test);

    // A duplicate (record type, DTYP) mapping must be rejected.
    assert(!PARAS_loadDeviceSupportDBD("tests/dbd_test_duplicate.dbd"));

    // Validation is all-or-nothing: a later unknown implementation must not
    // leave the preceding otherwise-valid declaration registered.
    assert(!PARAS_loadDeviceSupportDBD("tests/dbd_test_unknown_implementation.dbd"));
    assert(DeviceSupportRegistry::find("ai", "Atomic Should Not Register") == 0);

    assert(!PARAS_loadDeviceSupportDBD("tests/dbd_test_unknown_record.dbd"));
    assert(!PARAS_loadDeviceSupportDBD("tests/does_not_exist.dbd"));

    // The project DBD supplies the remaining Soft Channel mappings
    // (its ai mappings duplicate the test DBD, so load just what is needed).
    assert(DeviceSupportRegistry::registerSupport(
        "longin", "Soft Channel", DeviceImplementationRegistry::find("devLonginSoft")));
    assert(DeviceSupportRegistry::registerSupport(
        "ao", "Soft Channel", DeviceImplementationRegistry::find("devAoSoft")));
    assert(DeviceSupportRegistry::registerSupport(
        "structure", "Soft Channel", DeviceImplementationRegistry::find("devStructureSoft")));
}

/** @brief Checks: record links. */
static void testRecordLinks()
{
    PVDatabase database;
    PARASIOC ioc(database);

    {   // longin: CONSTANT INP overrides VAL.
        DBRecordDef def = makeRecord("longin", "T:LI");
        def.fields["VAL"] = "1";
        def.fields["INP"] = "42";
        PARASRecordInstance instance;
        assert(ioc.initializeRecord(def, instance));
        const PVValue::Node* value = instance.record.value.find("value");
        assert(value != 0 && value->int32Value == 42);
    }
    {   // longin without INP keeps VAL (legacy databases).
        DBRecordDef def = makeRecord("longin", "T:LI2");
        def.fields["VAL"] = "7";
        PARASRecordInstance instance;
        assert(ioc.initializeRecord(def, instance));
        assert(instance.record.value.find("value")->int32Value == 7);
    }
    {   // ai: CONSTANT INP, surrounding whitespace allowed.
        DBRecordDef def = makeRecord("ai", "T:AI");
        def.fields["INP"] = " 7.5 ";
        PARASRecordInstance instance;
        assert(ioc.initializeRecord(def, instance));
        assert(instance.record.value.find("value")->float64Value == 7.5);
    }
    {   // ai: a database link INP (2.2.0) is read by the IOC, not the
        // device: the record initializes, and the device sees no INP.
        DBRecordDef def = makeRecord("ai", "T:AIPV");
        def.fields["INP"] = "OTHER:PV";
        PARASRecordInstance instance;
        assert(ioc.initializeRecord(def, instance));
        assert(instance.inputLinks.size() == 1 && instance.inputLinks[0].link.record == "OTHER:PV");
        assert(instance.record.deviceInput.empty());
    }
    {   // ai: a malformed database link still fails loudly.
        DBRecordDef def = makeRecord("ai", "T:AIBAD");
        def.fields["INP"] = "OTHER:PV FOO";
        PARASRecordInstance instance;
        assert(!ioc.initializeRecord(def, instance));
    }
    {   // ao ignores INP, so INP is rejected instead of silently dropped.
        DBRecordDef def = makeRecord("ao", "T:AO");
        def.fields["INP"] = "5";
        PARASRecordInstance instance;
        assert(!ioc.initializeRecord(def, instance));
    }
    {   // ao: a database link OUT (2.2.0) is written by the IOC.
        DBRecordDef def = makeRecord("ao", "T:AOOUT");
        def.fields["OUT"] = "OTHER:PV PP";
        PARASRecordInstance instance;
        assert(ioc.initializeRecord(def, instance));
        assert(instance.outputLinks.size() == 1 && instance.outputLinks[0].link.pp);
        assert(instance.record.deviceOutput.empty());
    }
    {   // ao: a hardware address in OUT is still not supported by Soft Channel.
        DBRecordDef def = makeRecord("ao", "T:AOHW");
        def.fields["OUT"] = "@hardware 1";
        PARASRecordInstance instance;
        assert(!ioc.initializeRecord(def, instance));
    }
    {   // Generic structure records may use SCAN; it is not a value field.
        DBRecordDef def = makeRecord("structure", "T:S");
        def.fields["SCAN"] = "1 second";
        def.fields["x"] = "1.0";
        def.fieldTypes["x"] = "double";
        PARASRecordInstance instance;
        assert(ioc.initializeRecord(def, instance));
        assert(instance.scanPeriodMs == 1000);
        assert(instance.record.value.find("SCAN") == 0);
    }
}

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    assert(PARAS_registerRecordDeviceDriver());
    assert(PARAS_registerRecordDeviceDriver());  // idempotent

    testConstantParsing();
    testDbdLoading();
    testRecordLinks();

    std::puts("DeviceSupportDBDTest: PASS (DBD loading, CONSTANT INP parsing, INP/OUT validation, generic SCAN)");
    return 0;
}
