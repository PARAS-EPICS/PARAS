/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file DevSoftOutput.h
 * @brief Soft output: the record value is authoritative; no readback copy is
 *        needed.
 */
#ifndef PARAS_DEV_SOFT_OUTPUT_H
#define PARAS_DEV_SOFT_OUTPUT_H
#include "DeviceSupport.h"
/**
 * @brief Soft output: the record value is authoritative; no readback copy is
 *        needed.
 */
class DevSoftOutput : public DeviceSupport
{
public:
    long initRecord(PVRecord& record, void* privateData) override;
    long write(PVRecord& record, void* privateData) override;
    /** @brief No per-record data. */
    bool usesPrivateData() const override { return false; }
};
#endif
