/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file DevDmaKernel.h
 * @brief Device support "Kernel DMA" for ndarray (CAM) records (tutorial, part
 *        2).
 */
#ifndef PARAS_DEV_DMA_KERNEL_H
#define PARAS_DEV_DMA_KERNEL_H

#include "DeviceSupport.h"

/**
 * @brief Device support "Kernel DMA" for ndarray (CAM) records (tutorial, part
 *        2).
 *
 * FTVL must match the ring: "USHORT" for 16-bit frames (default), "UCHAR" for
 * 8-bit frames (module option bpp=1, or INP "\@sim:\<ms>:8").
 *
 *   record(ndarray, "TUT:DMA:IMAGE") {
 *       field(DTYP, "Kernel DMA")
 *       field(INP,  "@/dev/parasdma")    # or "\@sim" without the module
 *       field(SCAN, "I/O Intr")
 *       field(FTVL, "USHORT")
 *       field(DIMS, "640 480")           # must match the module's geometry
 *       field(NELM, "307200")
 *   }
 *
 * A reader thread waits for DMA-complete descriptors and calls
 * scanIoRequest(). read() publishes the newest frame straight from the
 * mapped DMA slot with ntndarray::setFrame() (one copy, into the record) and
 * then hands the slot back. A frame superseded before the IOC processed the
 * record is released unpublished and counted as skipped.
 *
 * Frame attributes: DmaFrame, Overruns (lost in the kernel, ring full),
 * Skipped (superseded in PARAS), IntegrityErrors (image does not match its
 * descriptor) and Slot. Linux only.
 */
class DevDmaKernel : public DeviceSupport
{
public:
    void* createPrivateData(PVRecord& record);
    void destroyPrivateData(void* data);
    long initRecord(PVRecord& record, void* privateData);
    long getIoIntInfo(int cmd, PVRecord& record, void* privateData,
                      paras::IoScanList*& list);
    long read(PVRecord& record, void* privateData);
    bool acceptsInputLink() const { return true; }
    bool providesTimeStamp() const { return true; }
};

#endif
