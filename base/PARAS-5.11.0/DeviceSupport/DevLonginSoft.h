/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_DEV_LONGIN_SOFT_H
#define PARAS_DEV_LONGIN_SOFT_H

#include "DevSoftScalar.h"

/*
 * Soft Channel device support for longin records.
 *
 * Identical to DevSoftScalar (the value lives in the record), plus CONSTANT
 * input links: a numeric INP sets the initial value. Without INP the record
 * keeps its VAL, as in earlier PARAS databases.
 */
class DevLonginSoft : public DevSoftScalar
{
public:
    long initRecord(PVRecord& record, void* privateData) override;
    bool acceptsInputLink() const override { return true; }
};

#endif
