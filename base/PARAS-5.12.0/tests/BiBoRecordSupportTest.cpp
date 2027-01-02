// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file BiBoRecordSupportTest.cpp
 * @brief bi and bo record support: ZNAM/ONAM choices, INP constants, bo writes
 *        through device support, only 0 and 1 accepted as initial values (a bad
 *        VAL is an init error, never an exception), and a client cannot
 *        redefine ZNAM/ONAM by a put.
 */
#include "PARASRegisterRecordDeviceDriver.h"
#include "DeviceImplementationRegistry.h"
#include "DeviceSupportRegistry.h"
#include "PARASIOC.h"
#include "PVDatabase.h"
#include "PVRecordFactory.h"
#include "PVRecord.h"
#include "RecordSupport.h"
#include "DeviceSupport.h"

#include <cassert>
#include <cstdio>
#include <string>
#include <vector>

static DBRecordDef makeRecord(const std::string& type, const std::string& name)
{
    DBRecordDef def;
    def.type = type;
    def.name = name;
    def.fields["DTYP"] = "Soft Channel";
    def.fields["VAL"] = "0";
    def.fields["ZNAM"] = "OFF";
    def.fields["ONAM"] = "ON";
    return def;
}

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    assert(PARAS_registerRecordDeviceDriver());
    assert(DeviceSupportRegistry::registerSupport(
        "bi", "Soft Channel", DeviceImplementationRegistry::find("devBiSoft")));
    assert(DeviceSupportRegistry::registerSupport(
        "bo", "Soft Channel", DeviceImplementationRegistry::find("devBoSoft")));

    PVDatabase database;
    PARASIOC ioc(database);

    // BI accepts a constant 0/1 input and retains the NTEnum choices.
    {
        DBRecordDef def = makeRecord("bi", "TEST:BI");
        def.fields["INP"] = "1";
        PARASRecordInstance instance;
        assert(ioc.initializeRecord(def, instance));
        const PVValue::Node* value = instance.record.value.find("value.index");
        const PVValue::Node* choices = instance.record.value.find("value.choices");
        assert(value && value->kind == PVValue::Kind::Int32 && value->int32Value == 1);
        assert(choices && choices->kind == PVValue::Kind::StringArray);
        assert(choices->stringArrayValue.size() == 2);
        assert(choices->stringArrayValue[0] == "OFF");
        assert(choices->stringArrayValue[1] == "ON");
        assert(instance.recordSupport->process(instance.record, instance.deviceSupport,
                                               instance.devicePrivate) == 0);
        assert(instance.recordSupport->write(instance.record, instance.deviceSupport,
                                             instance.devicePrivate) != 0);
    }
    // Invalid BI constant links must fail, not silently become false.
    {
        DBRecordDef def = makeRecord("bi", "TEST:BI_BAD");
        def.fields["INP"] = "2";
        PARASRecordInstance instance;
        assert(!ioc.initializeRecord(def, instance));
    }
    // BO supports only binary indices and routes writes through device support.
    {
        DBRecordDef def = makeRecord("bo", "TEST:BO");
        def.fields["VAL"] = "1";
        PARASRecordInstance instance;
        assert(ioc.initializeRecord(def, instance));
        assert(instance.record.value.find("value.index")->int32Value == 1);
        assert(instance.recordSupport->write(instance.record, instance.deviceSupport,
                                             instance.devicePrivate) == 0);
        assert(instance.record.value.setInt32("value.index", 2));
        assert(instance.recordSupport->write(instance.record, instance.deviceSupport,
                                             instance.devicePrivate) != 0);
    }
    // BI/BO accept only exact initial indices 0 and 1; malformed VAL must
    // return a normal initialization error, never throw out of the IOC.
    {
        const char* invalid[] = {"2", "-1", "1.7", "abc", "", "1abc"};
        for(std::size_t i = 0; i < sizeof(invalid)/sizeof(invalid[0]); ++i)
        {
            DBRecordDef def = makeRecord("bo", "TEST:BO_BAD");
            def.fields["VAL"] = invalid[i];
            PARASRecordInstance instance;
            assert(!ioc.initializeRecord(def, instance));
        }
    }

    // A BO client may write the enum index, but cannot redefine ZNAM/ONAM.
    {
        DBRecordDef def = makeRecord("bo", "TEST:BO_PUT");
        PARASRecordInstance* instance = new PARASRecordInstance();
        assert(ioc.initializeRecord(def, *instance));
        assert(ioc.addRecord(*instance));

        PVValue put;
        assert(put.setInt32("value.index", 1));
        assert(put.setStringArray("value.choices", std::vector<std::string>{"RENAMED_OFF", "RENAMED_ON"}));
        assert(!ioc.put("TEST:BO_PUT", put));

        PVSnapshot snapshot;
        assert(ioc.get("TEST:BO_PUT", snapshot));
        const PVValue::Node* choices = snapshot.value.find("value.choices");
        const PVValue::Node* index = snapshot.value.find("value.index");
        assert(choices && choices->kind == PVValue::Kind::StringArray);
        assert(choices->stringArrayValue.size() == 2);
        assert(choices->stringArrayValue[0] == "OFF");
        assert(choices->stringArrayValue[1] == "ON");
        assert(index && index->kind == PVValue::Kind::Int32 && index->int32Value == 0);

        PVValue validPut;
        assert(validPut.setInt32("value.index", 1));
        assert(ioc.put("TEST:BO_PUT", validPut));
        assert(ioc.get("TEST:BO_PUT", snapshot));
        index = snapshot.value.find("value.index");
        choices = snapshot.value.find("value.choices");
        assert(index && index->int32Value == 1);
        assert(choices && choices->stringArrayValue[0] == "OFF" &&
               choices->stringArrayValue[1] == "ON");
    }

    // During database load, a malformed BI/BO VAL skips only that record;
    // unrelated valid records still initialize and the IOC remains usable.
    {
        PVDatabase database2;
        PARASIOC ioc2(database2);
        DBRecordDef bad = makeRecord("bo", "TEST:SKIP_BAD_BO");
        bad.fields["VAL"] = "1.7";
        DBRecordDef good = makeRecord("bo", "TEST:GOOD_BO");
        good.fields["VAL"] = "1";
        std::vector<DBRecordDef> defs;
        defs.push_back(bad);
        defs.push_back(good);
        assert(ioc2.loadRecords(defs));
        assert(ioc2.findRecord("TEST:SKIP_BAD_BO") == 0);
        assert(ioc2.findRecord("TEST:GOOD_BO") != 0);
    }

    std::puts("BiBoRecordSupportTest: PASS");
    return 0;
}
