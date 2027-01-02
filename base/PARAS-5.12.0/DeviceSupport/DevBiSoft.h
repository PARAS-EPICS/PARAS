/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_DEV_BI_SOFT_H
#define PARAS_DEV_BI_SOFT_H
#include "DevSoftScalar.h"

/* Soft Channel binary input. Optional INP is a CONSTANT 0 or 1. */
class DevBiSoft : public DevSoftScalar
{
public:
    long initRecord(PVRecord& record, void* privateData) override;
    bool acceptsInputLink() const override { return true; }
};
#endif
