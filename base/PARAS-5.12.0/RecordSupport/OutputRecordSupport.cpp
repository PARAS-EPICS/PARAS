// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file OutputRecordSupport.cpp
 * @brief ao, longout and stringout. write() clamps ao/longout to DRVL..DRVH (as
 *        EPICS) and hands the value to the device; process() then applies the
 *        limit alarms to it.
 */
#include "OutputRecordSupport.h"
#include "DeviceSupport.h"
#include "PVRecord.h"
#include "RecordConvert.h"
#include "ValueAlarmSupport.h"
/** @brief Record support for output type `type`. */
OutputRecordSupport::OutputRecordSupport(const std::string& type) : recordType_(type) {}
long OutputRecordSupport::initRecord(PVRecord& record, int pass)
{
    (void)recordType_;
    if(pass == 0 && record.value.find("value") == nullptr) return -1;
    return 0;
}
long OutputRecordSupport::process(PVRecord& record, DeviceSupport* device, void* data)
{
    (void)device; (void)data;
    /* ao / longout: HIHI..LOLO on the value written, as EPICS checkAlarms()
     * (a no-op without active alarm limits, e.g. stringout). */
    paras::evaluateValueAlarm(record);
    return 0;
}
/**
 * @brief Write through the device support.
 *
 * As in EPICS, with DRVH > DRVL the value of an ao or longout is clamped to the
 * drive range; for ao the raw value (RVAL) is set too, for supports that write
 * it.
 */
long OutputRecordSupport::write(PVRecord& record, DeviceSupport* device, void* data)
{
    if(recordType_ == "ao" || recordType_ == "longout")
    {
        /* EPICS: with DRVH > DRVL the value written is clamped to the range. */
        PVValue::Node* v = record.value.find("value");
        if(v != nullptr && v->kind == PVValue::Kind::Float64)
            v->float64Value = paras::clampDrive(record, v->float64Value);
        else if(v != nullptr && v->kind == PVValue::Kind::Int32)
            v->int32Value = static_cast<int32_t>(paras::clampDrive(record, v->int32Value));
        /* ao: the raw value, for device supports that write RVAL. */
        if(recordType_ == "ao" && v != nullptr && v->kind == PVValue::Kind::Float64)
            paras::setFieldNumber(record, "RVAL", paras::engineeringToRaw(record, v->float64Value));
    }
    return device ? device->write(record, data) : -1;
}
