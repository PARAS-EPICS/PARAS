/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_GENERIC_RECORD_SUPPORT_H
#define PARAS_GENERIC_RECORD_SUPPORT_H

#include "RecordSupport.h"
#include <string>

/* Record lifecycle for array-valued and arbitrary structured PVs. */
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
