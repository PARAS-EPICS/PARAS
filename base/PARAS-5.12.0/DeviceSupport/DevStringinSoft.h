/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file DevStringinSoft.h
 * @brief stringin Soft Channel: INP may be a string constant, quoted or not,
 *        the initial VAL; it is cut to 39 characters, the EPICS MAX_STRING_SIZE
 *        less the terminating NUL.
 */
#ifndef PARAS_DEV_STRINGIN_SOFT_H
#define PARAS_DEV_STRINGIN_SOFT_H

#include "DevSoftScalar.h"

/**
 * @brief Soft Channel device support for stringin records.
 *
 * Identical to DevSoftScalar (the value lives in the record), plus CONSTANT
 * input links, as in EPICS: a constant INP sets the initial value (VAL).
 * Surrounding double quotes are removed; the text is cut to 39 characters
 * (EPICS MAX_STRING_SIZE 40 including the NUL). Without INP the record keeps
 * its VAL.
 */
class DevStringinSoft : public DevSoftScalar
{
public:
    long initRecord(PVRecord& record, void* privateData) override;
    bool acceptsInputLink() const override { return true; }
};

#endif
