// SPDX-License-Identifier: LicenseRef-PARAS
#include "GenericRecordSupport.h"
#include "DeviceSupport.h"
#include "PVRecord.h"

GenericRecordSupport::GenericRecordSupport(const std::string& recordType)
    : recordType_(recordType)
{}

long GenericRecordSupport::initRecord(PVRecord& record, int pass)
{
    (void)recordType_;
    if(pass == 0 && (record.type.root() == 0 ||
                     record.type.root()->type != PVATypeCode::Struct))
        return -1;
    return 0;
}

long GenericRecordSupport::process(PVRecord& record,
                                   DeviceSupport* deviceSupport,
                                   void* devicePrivate)
{
    return deviceSupport ? deviceSupport->read(record, devicePrivate) : -1;
}

long GenericRecordSupport::write(PVRecord& record,
                                 DeviceSupport* deviceSupport,
                                 void* devicePrivate)
{
    return deviceSupport ? deviceSupport->write(record, devicePrivate) : -1;
}
