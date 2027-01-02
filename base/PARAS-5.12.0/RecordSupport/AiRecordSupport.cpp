// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file AiRecordSupport.cpp
 * @brief The ai (analog input) record. One processing:
 *   1. the device support reads: either VAL directly (returns 0) or a raw
 *      value into RVAL (returns kDeviceReadRaw), which is converted to VAL
 *      with LINR/ESLO/EOFF (RecordConvert.h)
 *   2. the limit alarms HIHI, HIGH, LOW, LOLO with HYST are applied
 * A non-zero read status (no new data) leaves VAL and the alarm as they
 * were. SMOO smooths a converted value, as EPICS does:
 *   VAL = new * (1 - SMOO) + previous VAL * SMOO       (0 <= SMOO < 1)
 * except on the first conversion (the record still UDF) or when either
 * value is not finite, where VAL is the new value.
 */
#include "AiRecordSupport.h"
#include "DeviceSupport.h"
#include "ValueAlarmSupport.h"
#include "RecordConvert.h"
#include <cmath>

#include "PVRecord.h"

#include <cstdio>
#include <cstdarg>
#include "../PVA/PVALog.h"




/** @brief Nothing to set up. */
AiRecordSupport::AiRecordSupport()
{
}

/**
 * @brief Two-pass init as in EPICS; the checks are done by the common code.
 */
long AiRecordSupport::initRecord(
    PVRecord& record,
    int pass)
{
    PVA_LOG(LogLevel::DEBUG,
        "AiRecordSupport::initRecord(%s, pass=%d)",
        record.name.c_str(),
        pass);

    /*
     * EPICS record support initialization is two-pass.
     *
     * For this first PARAS implementation we only establish
     * the lifecycle. Validation and device-specific processing
     * will be added next.
     */

    return 0;
}
/**
 * @brief Read through the device support; a raw reading left in RVAL is
 *        converted (RecordConvert.h), then the value alarms are checked.
 */
long AiRecordSupport::process(PVRecord& record,
                              DeviceSupport* deviceSupport,
                              void* devicePrivate)
{
    PVA_LOG(LogLevel::DEBUG,
        "AiRecordSupport::process(%s)",
        record.name.c_str());

    if(deviceSupport == 0)
    {
        PVA_LOG(LogLevel::ERROR,
            "AiRecordSupport::process(%s): "
            "no Device Support",
            record.name.c_str());

        return -1;
    }

    /* For SMOO: the value before this processing, and whether the record
     * had one (EPICS's init flag: no smoothing until the first value). */
    const PVValue::Node* before = record.value.find("value");
    const double previous = (before != 0 && before->kind == PVValue::Kind::Float64)
                          ? before->float64Value : 0.0;
    const PVValue::Node* stat = record.value.find("alarm.status");
    const PVValue::Node* msg = record.value.find("alarm.message");
    const bool undefined = stat != 0 && msg != 0 && stat->kind == PVValue::Kind::Int32 &&
                           msg->kind == PVValue::Kind::String &&
                           stat->int32Value == 2 && msg->stringValue == "UDF";

    long status = deviceSupport->read(record, devicePrivate);
    if(status == kDeviceReadRaw)
    {
        /* The device left a raw reading in RVAL: convert it (RecordConvert.h). */
        double value = paras::rawToEngineering(record, paras::fieldNumber(record, "RVAL", 0.0));
        const double smoo = paras::fieldNumber(record, "SMOO", 0.0);
        if(smoo != 0.0 && !undefined && std::isfinite(value) && std::isfinite(previous))
            value = value * (1.0 - smoo) + previous * smoo;
        if(!record.value.setFloat64("value", value))
            return -1;
        status = 0;
    }

    if(status != 0)
        return status;

paras::evaluateValueAlarm(record);

return 0;
}

/**
 * @brief A put to an ai: passed to the device support (Soft Channel stores it).
 */
long AiRecordSupport::write(
    PVRecord& record,
    DeviceSupport* deviceSupport,
    void* devicePrivate)
{
    PVA_LOG(LogLevel::DEBUG,
        "AiRecordSupport::write(%s)",
        record.name.c_str());

    if(deviceSupport == 0)
    {
        PVA_LOG(LogLevel::ERROR,
            "AiRecordSupport::write(%s): "
            "no Device Support",
            record.name.c_str());

        return -1;
    }

    return deviceSupport->write(
        record,
        devicePrivate);
}
