/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file DevNDArraySoft.h
 * @brief NDArray Soft Channel (write side): checks that the dimensions describe
 *        the data and fills the sizes of the NTNDArray (uncompressedSize and
 *        compressedSize in bytes; for compressed data, as given by codec.name,
 *        only compressedSize).
 */
#ifndef PARAS_DEV_NDARRAY_SOFT_H
#define PARAS_DEV_NDARRAY_SOFT_H

#include "DeviceSupport.h"

/**
 * @brief Soft Channel for ndarray records: frames are written by clients (for
 *        example an image-processing pipeline doing a PVA PUT of an NTNDArray).
 *        write() accepts an uncompressed frame only if its element count equals
 *        the product of its dimension sizes, and refreshes uncompressedSize and
 *        compressedSize. read() keeps the current frame.
 */
class DevNDArraySoft : public DeviceSupport
{
public:
    long initRecord(PVRecord&, void*) override { return 0; }
    long read(PVRecord&, void*) override { return 0; }
    long write(PVRecord& record, void* privateData) override;
    /** @brief No per-record data. */
    bool usesPrivateData() const override { return false; }
};

#endif
