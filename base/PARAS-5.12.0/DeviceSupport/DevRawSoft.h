/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_DEV_RAW_SOFT_H
#define PARAS_DEV_RAW_SOFT_H

/**
 * @file DevRawSoft.h
 * @brief "Soft Channel" for mbbi, and "Raw Soft Channel" for ai, ao, mbbi,
 *        mbbo, mbbiDirect and mbboDirect, as in EPICS.
 *
 *   DevInputRawSoft   (ai, mbbi, mbbiDirect "Raw Soft Channel"): the input is
 *                     a raw value; a CONSTANT INP sets RVAL at initialization,
 *                     and every processing hands RVAL to the record, which
 *                     converts it (kDeviceReadRaw).
 *   DevOutputRawSoft  (ao, mbbo, mbboDirect "Raw Soft Channel"): the record
 *                     computes RVAL on every write; with no output link the
 *                     device has nothing more to do.
 *   DevMbbiSoft       (mbbi "Soft Channel"): a CONSTANT INP sets the state
 *                     index (0..15).
 */

#include "DevSoftScalar.h"

/**
 * @brief "Raw Soft Channel" for ai, mbbi and mbbiDirect: a CONSTANT INP sets
 *        RVAL, and every processing hands RVAL to the record to convert.
 */
class DevInputRawSoft : public DevSoftScalar
{
public:
    long initRecord(PVRecord& record, void* privateData) override;
    long read(PVRecord& record, void* privateData) override;
    bool acceptsInputLink() const override { return true; }
};

/**
 * @brief "Raw Soft Channel" for ao, mbbo and mbboDirect: the record computes
 *        RVAL; with no output link there is nothing more to do.
 */
class DevOutputRawSoft : public DevSoftScalar
{
};

/**
 * @brief "Soft Channel" for mbbi: a CONSTANT INP sets the state index (0..15).
 */
class DevMbbiSoft : public DevSoftScalar
{
public:
    long initRecord(PVRecord& record, void* privateData) override;
    bool acceptsInputLink() const override { return true; }
};

#endif
