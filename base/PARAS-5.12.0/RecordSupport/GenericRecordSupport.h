/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file GenericRecordSupport.h
 * @brief Record support for structure-valued types (structure, structureArray):
 *        processing reads through the device support, a put writes through it.
 */
#ifndef PARAS_GENERIC_RECORD_SUPPORT_H
#define PARAS_GENERIC_RECORD_SUPPORT_H

#include "RecordSupport.h"
#include <string>

/* Record lifecycle for array-valued and arbitrary structured PVs. */
/**
 * @brief Used by record types whose value is not a single number (arrays,
 *        structures): processing is "ask the device support to read"; a put is
 *        passed to the device support's write().
 */
class GenericRecordSupport : public RecordSupport
{
public:
    explicit GenericRecordSupport(const std::string& recordType);
    virtual long initRecord(PVRecord& record, int pass);
    virtual long process(PVRecord& record, DeviceSupport* deviceSupport,
                         void* devicePrivate);
    virtual long write(PVRecord& record, DeviceSupport* deviceSupport,
                       void* devicePrivate);
private:
    std::string recordType_;
};

#endif
