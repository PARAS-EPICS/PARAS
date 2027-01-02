/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PSEQ_DEV_RUN_H
#define PSEQ_DEV_RUN_H

/**
 * @file DevRun.h
 * @brief "pseqRun" device support: the run control records (DevRun.cpp, README
 *        "Runs").
 */

#include "DeviceSupport.h"

/**
 * @brief One device support class serves three record types; Kind says which,
 *        and the module registers one object per kind.
 *
 * Stringin/Waveform records show the run state (read), the Stringout record
 * takes run commands (write). The *Link() functions tell the IOC whether INP or
 * OUT is ours to parse ("@..."), as for "BPM Sim".
 */
class DevRun : public DeviceSupport
{
public:
    /** @brief The record type this instance serves. */
    enum Kind { Stringin, Stringout, Waveform };
    /** @brief Device support for record type `kind`. */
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
