/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_OUTPUT_RECORD_SUPPORT_H
#define PARAS_OUTPUT_RECORD_SUPPORT_H
#include "RecordSupport.h"
#include <string>
/* Output records drive the device on write; processing must not read the device. */
// Used for ao, bo, longout, stringout: write() (a put, or the record's
// own DOL/OMSL) clamps ao/longout to DRVL..DRVH and hands the value to the
// device support; process() applies the limit alarms to the value written.
class OutputRecordSupport : public RecordSupport
{
public:
    explicit OutputRecordSupport(const std::string& recordType);
    long initRecord(PVRecord& record, int pass) override;
    long process(PVRecord& record, DeviceSupport* deviceSupport, void* devicePrivate) override;
    long write(PVRecord& record, DeviceSupport* deviceSupport, void* devicePrivate) override;
private:
    std::string recordType_;
};
#endif
