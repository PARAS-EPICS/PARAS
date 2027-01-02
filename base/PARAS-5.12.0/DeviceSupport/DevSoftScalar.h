/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file DevSoftScalar.h
 * @brief "Soft Channel" for scalar records: no hardware.
 */
#ifndef PARAS_DEV_SOFT_SCALAR_H
#define PARAS_DEV_SOFT_SCALAR_H

#include "DeviceSupport.h"

/**
 * @brief "Soft Channel" for scalar records: no hardware.
 *
 * The value is whatever the record holds: set by a put, by an input link or by
 * the .db's VAL. read() and write() therefore have nothing to fetch or send.
 */
class DevSoftScalar : public DeviceSupport
{
public:
    virtual long initRecord(PVRecord& record, void* privateData);
    virtual long read(PVRecord& record, void* privateData);
    virtual long write(PVRecord& record, void* privateData);
    virtual long syncPrivateState(PVRecord& record, void* privateData);
    virtual void* createPrivateData(PVRecord& record);
    virtual void destroyPrivateData(void* data);
    /** @brief No per-record data. */
    bool usesPrivateData() const override { return false; }
};

#endif
