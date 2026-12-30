/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_DEV_SOFT_SCALAR_H
#define PARAS_DEV_SOFT_SCALAR_H

#include "DeviceSupport.h"

class DevSoftScalar : public DeviceSupport
{
public:
    virtual long initRecord(PVRecord& record, void* privateData);
    virtual long read(PVRecord& record, void* privateData);
    virtual long write(PVRecord& record, void* privateData);
    virtual long syncPrivateState(PVRecord& record, void* privateData);
    virtual void* createPrivateData(PVRecord& record);
    virtual void destroyPrivateData(void* data);
    bool usesPrivateData() const override { return false; }
};

#endif
