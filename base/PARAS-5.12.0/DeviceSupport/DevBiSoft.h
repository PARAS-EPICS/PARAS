/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file DevBiSoft.h
 * @brief bi Soft Channel: as in EPICS, INP may be a constant (0 or 1) giving
 *        the initial state; otherwise the value is put by clients or links.
 */
#ifndef PARAS_DEV_BI_SOFT_H
#define PARAS_DEV_BI_SOFT_H
#include "DevSoftScalar.h"

/**
 * @brief Soft Channel binary input.
 *
 * Optional INP is a CONSTANT 0 or 1.
 */
class DevBiSoft : public DevSoftScalar
{
public:
    long initRecord(PVRecord& record, void* privateData) override;
    bool acceptsInputLink() const override { return true; }
};
#endif
