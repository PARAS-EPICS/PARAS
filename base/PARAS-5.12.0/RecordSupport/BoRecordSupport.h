/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file BoRecordSupport.h
 * @brief The bo (binary output) record: a put (or processing with DOL) writes 0
 *        or 1 to the device; ZSV/OSV/COSV give state alarms on the value
 *        written.
 */
#ifndef PARAS_BO_RECORD_SUPPORT_H
#define PARAS_BO_RECORD_SUPPORT_H
#include "RecordSupport.h"

/**
 * @brief EPICS-style binary output record backed by an NTEnum (0=ZNAM, 1=ONAM).
 */
class BoRecordSupport : public RecordSupport
{
public:
    long initRecord(PVRecord& record, int pass) override;
    long process(PVRecord& record, DeviceSupport* deviceSupport, void* devicePrivate) override;
    long write(PVRecord& record, DeviceSupport* deviceSupport, void* devicePrivate) override;
};
#endif
