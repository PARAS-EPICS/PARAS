// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file BiRecordSupport.cpp
 * @brief The bi (binary input) record: the device reads 0 or 1 (or a raw value
 *        in RVAL, with MASK), then the state alarms ZSV/OSV and the
 *        change-of-state alarm COSV are applied (BinaryStateAlarm.h).
 */
#include "BiRecordSupport.h"
#include "DeviceSupport.h"
#include "PVRecord.h"
#include "BinaryStateAlarm.h"

long BiRecordSupport::initRecord(PVRecord& record, int pass)
{
    if(pass != 0) return 0;
    const PVValue::Node* value = record.value.find("value.index");
    const PVValue::Node* choices = record.value.find("value.choices");
    if(value == 0 || value->kind != PVValue::Kind::Int32 ||
       value->int32Value < 0 || value->int32Value > 1 ||
       choices == 0 || choices->kind != PVValue::Kind::StringArray ||
       choices->stringArrayValue.size() != 2)
        return -1;
    return 0;
}

long BiRecordSupport::process(PVRecord& record, DeviceSupport* device, void* data)
{
    const long status = device ? device->read(record, data) : -1;
    if(status >= 0)
        paras::setBinaryStateAlarm(record);   // ZSV / OSV / COSV
    return status;
}

/**
 * @brief A binary input is read-only; client PUTs must not turn it into an
 *        output.
 */
long BiRecordSupport::write(PVRecord& record, DeviceSupport* device, void* data)
{
    (void)record; (void)device; (void)data;
    return -1;
}
