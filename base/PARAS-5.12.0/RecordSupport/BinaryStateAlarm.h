/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_BINARY_STATE_ALARM_H
#define PARAS_BINARY_STATE_ALARM_H

/**
 * @file BinaryStateAlarm.h
 * @brief State alarms of bi and bo, as EPICS biRecord/boRecord checkAlarms():
 *        ZSV while the value is 0, OSV while it is 1 (status STATE), and COSV
 *        when the value differs from the last alarmed value LALM (status COS,
 *        if more severe).
 *
 * Sets the alarm to NO_ALARM when none applies; a device alarm
 * (DeviceSupport::deviceAlarm) is applied after this by the IOC.
 */

#include "PVRecord.h"
#include "RecordFields.h"
#include "AlarmStatus.h"

#include <string>

namespace paras {

/** @brief A severity field as the .db writes it ("MAJOR") or as a number. */
inline int binarySeverityOf(const PVRecord& record, const char* field)
{
    const std::string t = fieldText(record, field, "NO_ALARM");
    if(t == "MINOR" || t == "1") return 1;
    if(t == "MAJOR" || t == "2") return 2;
    if(t == "INVALID" || t == "3") return 3;
    return 0;
}

/**
 * @brief Example: a vacuum valve bi with ZSV "MAJOR" is in MAJOR alarm while it
 *        reads 0 (closed); with COSV "MINOR" every change of state is a MINOR
 *        alarm for one processing.
 *
 * LALM remembers the last state seen.
 */
inline void setBinaryStateAlarm(PVRecord& record)
{
    const PVValue::Node* v = record.value.find("value.index");
    if(v == 0 || v->kind != PVValue::Kind::Int32)
        return;
    const int index = v->int32Value;
    int severity = binarySeverityOf(record, index == 0 ? "ZSV" : "OSV");
    const char* condition = severity > 0 ? "STATE" : "NO_ALARM";
    const int last = static_cast<int>(fieldNumber(record, "LALM", -1));
    const int cos = binarySeverityOf(record, "COSV");
    if(last >= 0 && last != index && cos > severity)
    {
        severity = cos;
        condition = "COS";
    }
    setFieldNumber(record, "LALM", index);
    record.value.setInt32("alarm.severity", severity);
    record.value.setInt32("alarm.status", severity > 0 ? pvaAlarmStatus(condition) : 0);
    record.value.setString("alarm.message", condition);
}

} // namespace paras

#endif
