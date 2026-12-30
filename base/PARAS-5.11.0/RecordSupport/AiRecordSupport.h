/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef AI_RECORD_SUPPORT_H
#define AI_RECORD_SUPPORT_H

#include "RecordSupport.h"

class PVRecord;
class DeviceSupport;

class AiRecordSupport : public RecordSupport
{
public:
	 AiRecordSupport();
    virtual long initRecord(PVRecord& record, int pass);

    virtual long process(PVRecord& record,
                         DeviceSupport* deviceSupport,
                         void* devicePrivate);

    virtual long write(PVRecord& record,
                       DeviceSupport* deviceSupport,
                       void* devicePrivate);

};

#endif
