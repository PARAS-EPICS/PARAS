/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PSEQ_DEV_RUN_H
#define PSEQ_DEV_RUN_H

/* "pseqRun" device support: the run control records (DevRun.cpp, README "Runs"). */

#include "DeviceSupport.h"

class DevRun : public DeviceSupport
{
public:
    enum Kind { Stringin, Stringout, Waveform };
    explicit DevRun(Kind kind) : kind_(kind) {}

    void* createPrivateData(PVRecord& record) override;
    void destroyPrivateData(void* data) override;
    long initRecord(PVRecord& record, void* privateData) override;
    long getIoIntInfo(int cmd, PVRecord& record, void* privateData, paras::IoScanList*& list) override;
    long read(PVRecord& record, void* privateData) override;
    long write(PVRecord& record, void* privateData) override;
    std::string writeError(void* privateData) const override;
    bool acceptsInputLink() const override { return kind_ != Stringout; }
    bool acceptsOutputLink() const override { return kind_ == Stringout; }

private:
    Kind kind_;
};

#endif
