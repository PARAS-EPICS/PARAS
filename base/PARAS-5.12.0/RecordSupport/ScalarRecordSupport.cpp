// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ScalarRecordSupport.cpp
 * @brief longin and stringin: the device reads the value; longin then applies
 *        the limit alarms (stringin has none).
 */
#include "ScalarRecordSupport.h"
#include "ValueAlarmSupport.h"
#include "DeviceSupport.h"
#include "PVRecord.h"
#include <cstdio>
#include "../PVA/PVALog.h"

/** @brief Record support for `recordType`. */
ScalarRecordSupport::ScalarRecordSupport(const std::string& recordType)
    : recordType_(recordType)
{
}

long ScalarRecordSupport::initRecord(PVRecord& record, int pass)
{
    if(pass == 0)
    {
        const PVValue::Node* value = record.value.find("value");
        if(value == 0 || value->kind == PVValue::Kind::None)
        {
            PVA_LOG(LogLevel::ERROR,"ScalarRecordSupport::initRecord(%s): missing value field",
                        record.name.c_str());
            return -1;
        }
    }
    return 0;
}

long ScalarRecordSupport::process(PVRecord& record,
                                 DeviceSupport* deviceSupport,
                                 void* devicePrivate)
{
    if(deviceSupport == 0)
        return -1;
    const long status = deviceSupport->read(record, devicePrivate);
    /* longin: HIHI..LOLO as EPICS (a no-op without alarm limits: stringin). */
    if(status == 0)
        paras::evaluateValueAlarm(record);
    return status;
}

long ScalarRecordSupport::write(PVRecord& record,
                               DeviceSupport* deviceSupport,
                               void* devicePrivate)
{
    if(deviceSupport == 0)
        return -1;
    return deviceSupport->write(record, devicePrivate);
}
