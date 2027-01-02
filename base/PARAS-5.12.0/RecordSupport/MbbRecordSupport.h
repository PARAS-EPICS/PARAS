/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_MBB_RECORD_SUPPORT_H
#define PARAS_MBB_RECORD_SUPPORT_H

/**
 * @file MbbRecordSupport.h
 * @brief Multi-bit binary records, as in EPICS:
 *
 *   mbbi        value: state index (NTEnum); states ZRST..FFST with raw values
 *               ZRVL..FFVL and severities ZRSV..FFSV; UNSV for a raw value
 *               matching no state; COSV on a change of state. A raw reading
 *               (RVAL, from "Raw Soft Channel" or hardware) is masked
 *               (MASK, or NOBT bits) and shifted right by SHFT, then matched
 *               against ZRVL..FFVL; if no state value is defined it is the
 *               index itself.
 *   mbbo        the reverse: RVAL = state value (or the index) << SHFT, and the
 *               same state alarms.
 *   mbbiDirect  value: integer; a raw reading becomes (RVAL & MASK) >> SHFT.
 *               Bits B0..B1F of the value.
 *   mbboDirect  value: integer; RVAL = (VAL << SHFT) & MASK.
 */

#include "RecordSupport.h"
#include "DeviceSupport.h"

#include <stdint.h>

class PVRecord;

namespace paras {

/** @brief Shared helpers (also used by tests and the CA field view). */
uint32_t mbbMask(const PVRecord& record);        ///< MASK, or NOBT bits << SHFT, or all bits
bool     mbbStateValuesDefined(const PVRecord& record);
uint32_t mbbStateValue(const PVRecord& record, int index);
int      mbbStateSeverity(const PVRecord& record, int index);  ///< ZRSV..FFSV (0..3)
/** @brief Index of the state whose value equals `raw`, or -1. */
int      mbbStateFromRaw(const PVRecord& record, uint32_t raw);

} // namespace paras

/**
 * @brief The mbbi record: up to 16 states with their raw values, names and
 *        severities.
 */
class MbbiRecordSupport : public RecordSupport
{
public:
    long initRecord(PVRecord& record, int pass) override;
    long process(PVRecord& record, DeviceSupport* device, void* data) override;
    /**
     * @brief A client may write VAL, as EPICS allows for input records (e.g. a
     *        status written by a program); processing follows.
     */
    long write(PVRecord& record, DeviceSupport* device, void* data) override
    {
        return device ? device->write(record, data) : 0;
    }
};

/** @brief The mbbo record: a state written to the device as its raw value. */
class MbboRecordSupport : public RecordSupport
{
public:
    long initRecord(PVRecord& record, int pass) override;
    long process(PVRecord& record, DeviceSupport* device, void* data) override;
    long write(PVRecord& record, DeviceSupport* device, void* data) override;
};

/** @brief The mbbiDirect record: a 32-bit value read as bits B0..B1F. */
class MbbiDirectRecordSupport : public RecordSupport
{
public:
    long initRecord(PVRecord& record, int pass) override;
    long process(PVRecord& record, DeviceSupport* device, void* data) override;
    long write(PVRecord& record, DeviceSupport* device, void* data) override
    {
        return device ? device->write(record, data) : 0;
    }
};

/** @brief The mbboDirect record: a 32-bit value written from bits B0..B1F. */
class MbboDirectRecordSupport : public RecordSupport
{
public:
    long initRecord(PVRecord& record, int pass) override;
    long process(PVRecord& record, DeviceSupport* device, void* data) override;
    long write(PVRecord& record, DeviceSupport* device, void* data) override;
};

#endif
