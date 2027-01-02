/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file DevAiSoft.h
 * @brief "Soft Channel" for ai: the value comes from INP (a link to another
 *        record, fetched by the IOC before processing) or from a constant.
 */
#ifndef DEV_AI_SOFT_H
#define DEV_AI_SOFT_H

#include "DeviceSupport.h"

class PVRecord;

/**
 * @brief Soft Channel device support for ai records.
 *
 * The current source value is kept in per-record private data: read() copies it
 * into the record, and a client write updates it.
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

    /** @brief Accepts a numeric CONSTANT INP as the initial value. */
    bool acceptsInputLink() const override { return true; }
};

#endif
