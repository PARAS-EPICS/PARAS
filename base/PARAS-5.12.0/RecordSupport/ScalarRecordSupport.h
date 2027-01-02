/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file ScalarRecordSupport.h
 * @brief longin and stringin: the device reads the value; longin then applies
 *        the limit alarms (stringin has none).
 */
#ifndef PARAS_SCALAR_RECORD_SUPPORT_H
#define PARAS_SCALAR_RECORD_SUPPORT_H

#include "RecordSupport.h"
#include <string>

/**
 * @brief Shared lifecycle for scalar records whose value is stored in
 *        PVValue::Node "value".
 *
 * The registered record type determines the schema; device support performs the
 * actual read/write operation.
 */
class ScalarRecordSupport : public RecordSupport
{
public:
    explicit ScalarRecordSupport(const std::string& recordType);

    virtual long initRecord(PVRecord& record, int pass);
    virtual long process(PVRecord& record,
                         DeviceSupport* deviceSupport,
                         void* devicePrivate);
    virtual long write(PVRecord& record,
                       DeviceSupport* deviceSupport,
                       void* devicePrivate);

private:
    std::string recordType_;
};

#endif
