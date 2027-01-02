/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_RECORD_ALARM_H
#define PARAS_RECORD_ALARM_H

/**
 * @file RecordAlarm.h
 * @brief Clearing the "undefined" alarm.
 *
 * Records are created with status 2 (UDF), message "UDF" and the severity
 * of their UDFS field (INVALID by default): the value has never been read
 * or written. As in EPICS, a successful
 * processing (scan, I/O Intr, event, forward link, PINI, PUT) defines the
 * value, so the IOC clears UDF afterwards. Records with value alarms already
 * have their alarm set by the value-alarm evaluation; any other alarm a
 * device or record support set is left alone, because only the exact UDF
 * state is cleared.
 */

#include "PVRecord.h"

namespace paras {

/**
 * @brief Device support may call this too, from initRecord() after it has read
 *        the device's present value (a readback), so the record starts defined.
 */
inline void clearUndefinedAlarm(PVRecord& record)
{
    const PVValue::Node* status = record.value.find("alarm.status");
    const PVValue::Node* message = record.value.find("alarm.message");
    const PVValue::Node* severity = record.value.find("alarm.severity");

    if(status == 0 || message == 0 || severity == 0 ||
       status->kind != PVValue::Kind::Int32 ||
       message->kind != PVValue::Kind::String ||
       severity->kind != PVValue::Kind::Int32)
        return;

    if(status->int32Value != 2 || message->stringValue != "UDF")
        return;

    record.value.setInt32("alarm.severity", 0);
    record.value.setInt32("alarm.status", 0);
    record.value.setString("alarm.message", "NO_ALARM");
}

} // namespace paras

#endif
