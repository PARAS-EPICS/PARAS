/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_WAVEFORM_RECORD_SUPPORT_H
#define PARAS_WAVEFORM_RECORD_SUPPORT_H
#include "RecordSupport.h"
class WaveformRecordSupport : public RecordSupport
{
public:
    long initRecord(PVRecord& record, int pass) override;
    long process(PVRecord& record, DeviceSupport* deviceSupport, void* devicePrivate) override;
    long write(PVRecord& record, DeviceSupport* deviceSupport, void* devicePrivate) override;
};
#endif
