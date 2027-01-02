// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file BoRecordSupport.cpp
 * @brief The bo (binary output) record: a put (or processing with DOL) writes 0
 *        or 1 to the device; ZSV/OSV/COSV give state alarms on the value
 *        written.
 */
#include "BoRecordSupport.h"
#include "DeviceSupport.h"
#include "PVRecord.h"
#include "BinaryStateAlarm.h"

namespace {
/** @brief True when the bo value is an index 0 or 1 with two state names. */
bool validBinaryValue(const PVRecord& record)
{
    const PVValue::Node* value = record.value.find("value.index");
    const PVValue::Node* choices = record.value.find("value.choices");
    return value != 0 && value->kind == PVValue::Kind::Int32 &&
           value->int32Value >= 0 && value->int32Value <= 1 &&
           choices != 0 && choices->kind == PVValue::Kind::StringArray &&
           choices->stringArrayValue.size() == 2;
}
}

long BoRecordSupport::initRecord(PVRecord& record, int pass)
{
    if(pass == 0 && !validBinaryValue(record)) return -1;
    return 0;
}

long BoRecordSupport::process(PVRecord& record, DeviceSupport* device, void* data)
{
    (void)device; (void)data;
    /* Output records are driven by writes; processing does not read
     * hardware. It sets the state alarms (ZSV / OSV / COSV), as EPICS. */
    if(validBinaryValue(record))
        paras::setBinaryStateAlarm(record);
    return 0;
}

long BoRecordSupport::write(PVRecord& record, DeviceSupport* device, void* data)
{
    if(!validBinaryValue(record) || device == 0) return -1;
    return device->write(record, data);
}
