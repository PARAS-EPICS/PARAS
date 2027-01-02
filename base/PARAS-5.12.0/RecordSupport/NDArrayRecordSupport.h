/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file NDArrayRecordSupport.h
 * @brief The ndarray record: an image (NTNDArray, the areaDetector structure)
 *        as one PV.
 */
#ifndef PARAS_NDARRAY_RECORD_SUPPORT_H
#define PARAS_NDARRAY_RECORD_SUPPORT_H

#include "RecordSupport.h"

/**
 * @brief Record support for `ndarray` records, served as NTNDArray
 *        (N-dimensional detector data such as camera images).
 *
 * process(): device read() supplies a new frame (e.g. a camera driver).
 * write():   a client-written frame is checked against NELM, then passed to
 *            device write().
 */
class NDArrayRecordSupport : public RecordSupport
{
public:
    long initRecord(PVRecord& record, int pass) override;
    long process(PVRecord& record, DeviceSupport* device, void* privateData) override;
    long write(PVRecord& record, DeviceSupport* device, void* privateData) override;
};

#endif
