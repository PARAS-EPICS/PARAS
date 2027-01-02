/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file DevBpmSoft.h
 * @brief "Soft Channel" device support for the bpm record: nothing to
 *        initialise and nothing to read.
 */
#ifndef DEV_BPM_SOFT_H
#define DEV_BPM_SOFT_H

#include "DeviceSupport.h"

/*
 * Device support "Soft Channel" for the bpm record: no hardware. The button
 * amplitudes A, B, C, D are written into the record by other records'
 * output links, as you would write the A..L inputs of a calc:
 *
 *   record(ao, "$(P):A") { field(OUT, "$(P):BPM.A NPP") ... }
 *   ...
 *   record(ao, "$(P):D") { field(OUT, "$(P):BPM.D PP") ... }   # processes it
 *
 * Use it to feed a bpm record from another IOC's digitiser records, from a
 * sequence, or in tests. read() has nothing to fetch, so it succeeds.
 */
/**
 * @brief DeviceSupport is the base class of every device support (EPICS "device
 *        support", the dset).
 *
 * A record support calls its read() (input records) or write() (output records)
 * during processing; initRecord() runs once at iocInit. usesPrivateData()
 * false: this one keeps no state per record.
 */
class DevBpmSoft : public DeviceSupport
{
public:
    long initRecord(PVRecord& record, void* privateData);
    long read(PVRecord& record, void* privateData);
    bool usesPrivateData() const { return false; }
};

#endif
