/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file DevIrqKernel.h
 * @brief Device support "Kernel IRQ" (tutorial): reads the parasirq kernel
 *        module.
 */
#ifndef PARAS_DEV_IRQ_KERNEL_H
#define PARAS_DEV_IRQ_KERNEL_H

#include "DeviceSupport.h"

/**
 * @brief Device support "Kernel IRQ" (tutorial): reads the parasirq kernel
 *        module.
 *
 *   record(irqin, "TUT:IRQ:VALUE") {
 *       field(DTYP, "Kernel IRQ")
 *       field(INP,  "@/dev/parasirq")       # default if INP is empty
 *       field(SCAN, "I/O Intr")
 *   }
 *
 * Each record opens the device and starts one reader thread. The thread
 * sleeps in poll() until the kernel reports an interrupt, reads the sample
 * and calls paras::scanIoRequest(); the IOC's I/O scan task then processes
 * the record, and read() below copies the sample into it. Nothing runs in
 * the reader thread except the device read: record processing, alarms and
 * monitor updates all happen on the IOC side.
 *
 * read() fills value, irq.count and timeStamp (the kernel's interrupt time,
 * so providesTimeStamp() is true). Linux only.
 */
class DevIrqKernel : public DeviceSupport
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
