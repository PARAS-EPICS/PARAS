/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file AiRecordSupport.h
 * @brief The ai (analog input) record. One processing: 1. the device support
 *        reads: either VAL directly (returns 0) or a raw value into RVAL
 *        (returns kDeviceReadRaw), which is converted to VAL with
 *        LINR/ESLO/EOFF (RecordConvert.h) 2. the limit alarms HIHI, HIGH, LOW,
 *        LOLO with HYST are applied A non-zero read status (no new data) leaves
 *        VAL and the alarm as they were. SMOO smooths a converted value, as
 *        EPICS does: VAL = new * (1 - SMOO) + previous VAL * SMOO (0 <= SMOO <
 *        1) except on the first conversion (the record still UDF) or when
 *        either value is not finite, where VAL is the new value.
 */
#ifndef AI_RECORD_SUPPORT_H
#define AI_RECORD_SUPPORT_H

#include "RecordSupport.h"

class PVRecord;
class DeviceSupport;

/**
 * @brief The analog input record. process(): the device support reads a value
 *        (or a raw value in RVAL, converted with ESLO/EOFF or LINR,
 *        RecordConvert.h), then the limit alarms HIHI ...
 *
 * LOLO are applied to it (ValueAlarmSupport.h).
 */
class AiRecordSupport : public RecordSupport
{
public:
	 AiRecordSupport();
    virtual long initRecord(PVRecord& record, int pass);

    virtual long process(PVRecord& record,
                         DeviceSupport* deviceSupport,
                         void* devicePrivate);

    virtual long write(PVRecord& record,
                       DeviceSupport* deviceSupport,
                       void* devicePrivate);

};

#endif
