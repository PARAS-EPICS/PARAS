/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef DEV_AI_SOFT_H
#define DEV_AI_SOFT_H

#include "DeviceSupport.h"

class PVRecord;

/*
 * Soft Channel device support for ai records. The current source value is
 * kept in per-record private data: read() copies it into the record, and a
 * client write updates it.
 */
class DevAiSoft : public DeviceSupport
{
public:
    DevAiSoft();

    virtual long initRecord(PVRecord& record,
                            void* privateData);

    virtual long read(PVRecord& record,
                      void* privateData);

    virtual long write(PVRecord& record,
                       void* privateData);

    virtual void* createPrivateData(PVRecord& record);

    virtual void destroyPrivateData(void* data);

    /* Accepts a numeric CONSTANT INP as the initial value. */
    bool acceptsInputLink() const override { return true; }
};

#endif
