/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_BI_RECORD_SUPPORT_H
#define PARAS_BI_RECORD_SUPPORT_H
#include "RecordSupport.h"

/* EPICS-style binary input record backed by an NTEnum (0=ZNAM, 1=ONAM). */
// The value is an enum: value.index 0 or 1, value.choices the two state
// names. ZSV/OSV and COSV give the state and change-of-state alarms
// (BinaryStateAlarm.h).
class BiRecordSupport : public RecordSupport
{
public:
    long initRecord(PVRecord& record, int pass) override;
    long process(PVRecord& record, DeviceSupport* deviceSupport, void* devicePrivate) override;
    long write(PVRecord& record, DeviceSupport* deviceSupport, void* devicePrivate) override;
};
#endif
