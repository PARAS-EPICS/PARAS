/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_RECORD_TIME_STAMP_H
#define PARAS_RECORD_TIME_STAMP_H

/**
 * @file RecordTimeStamp.h
 * @brief Record timestamping (the PARAS equivalent of recGblGetTimeStamp).
 *
 * The IOC stamps a record after it is processed successfully (scan, I/O
 * Intr, event, forward link, PUT), while the record is still locked, so
 * the timestamp published to GET and MONITOR clients belongs to the value.
 *
 * TSE (time stamp event), as in EPICS:
 *    0  IOC sets timeStamp to the current time (default)
 *   -2  device support sets timeStamp itself; the IOC leaves it alone
 * Without a TSE field the default comes from the device support:
 * DeviceSupport::providesTimeStamp() true -> -2, otherwise 0.
 * Other TSE values (event-system times) are not implemented and are
 * rejected at load.
 *
 * Only records whose type has timeStamp.secondsPastEpoch (Int64) and
 * timeStamp.nanoseconds (Int32) are stamped; no fields are ever created.
 * If no valid time is available (FreeRTOS before the clock is set), the
 * timestamp is left unchanged.
 */

#include "OSALTime.h"
#include "PVRecord.h"

namespace paras {

/**
 * @brief TSE values with a special meaning: 0 the current time, -2 the device
 *        support sets the time stamp.
 */
enum
{
    TSE_CURRENT_TIME = 0,
    TSE_DEVICE_TIME = -2
};

/**
 * @brief True when the record's value has a time stamp
 *        (timeStamp.secondsPastEpoch and nanoseconds).
 */
inline bool recordHasTimeStamp(const PVRecord& record)
{
    const PVValue::Node* s = record.value.find("timeStamp.secondsPastEpoch");
    const PVValue::Node* n = record.value.find("timeStamp.nanoseconds");
    return s != 0 && s->kind == PVValue::Kind::Int64 &&
           n != 0 && n->kind == PVValue::Kind::Int32;
}

/**
 * @brief Set the record's time stamp.
 *
 * @return false when it has none
 */
inline bool setRecordTimeStamp(PVRecord& record, const pva::osal::TimeStamp& t)
{
    if(!recordHasTimeStamp(record))
        return false;
    return record.value.setInt64("timeStamp.secondsPastEpoch", t.secondsPastEpoch) &&
           record.value.setInt32("timeStamp.nanoseconds", t.nanoseconds);
}

/** @brief Apply the record's TSE after successful processing. */
inline void stampProcessedRecord(PVRecord& record, int tse)
{
    if(tse != TSE_CURRENT_TIME || !recordHasTimeStamp(record))
        return;

    pva::osal::TimeStamp now;
    if(pva::osal::getCurrentTime(now))
        setRecordTimeStamp(record, now);
}

} // namespace paras

#endif
