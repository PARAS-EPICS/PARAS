/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef AI_RECORD_SUPPORT_H
#define AI_RECORD_SUPPORT_H

#include "RecordSupport.h"

class PVRecord;
class DeviceSupport;

// The analog input record. process(): the device support reads a value
// (or a raw value in RVAL, converted with ESLO/EOFF or LINR, RecordConvert.h),
// then the limit alarms HIHI ... LOLO are applied to it (ValueAlarmSupport.h).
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
