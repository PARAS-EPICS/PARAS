/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file DmaSource.h
 * @brief What the "Kernel DMA" device support needs from a DMA ring (tutorial).
 */
#ifndef PARAS_DMA_SOURCE_H
#define PARAS_DMA_SOURCE_H

#include "../kernel/parasdma.h"

#include <stdint.h>
#include <string>

/**
 * @brief What the "Kernel DMA" device support needs from a DMA ring (tutorial).
 *
 * KernelDmaSource talks to /dev/parasdma: ioctl for geometry, mmap for the
 * ring, poll/read for completed frames, ioctl to release a slot.
 * SimDmaSource ("\@sim" in INP) runs the same ring rules inside the IOC, for
 * machines where the module cannot be loaded; it behaves like the module,
 * including overruns when every slot is in use.
 */
class DmaSource
{
public:
    /** @brief Closes the source. */
    virtual ~DmaSource() {}

    /** @brief Open the ring; on failure return false with a message. */
    virtual bool open(std::string& error) = 0;
    /** @brief The ring's geometry (valid after open()). */
    virtual const parasdma_info& info() const = 0;

    /**
     * @brief Wait up to timeoutMs for a completed frame: 1 = got one (the slot
     *        is now owned by the caller), 0 = timeout, -1 = error.
     */
    virtual int waitFrame(parasdma_frame& frame, int timeoutMs) = 0;

    /** @brief Pixel bytes of an owned slot, valid until release(slot). */
    virtual const uint8_t* slotData(uint32_t slot) const = 0;

    /** @brief Hand a slot back to the DMA engine. */
    virtual void release(uint32_t slot) = 0;

    /**
     * @brief "@/dev/parasdma" -> kernel module; "\@sim", "\@sim:\<ms>" or
     *        "\@sim:\<ms>:\<bits>" (bits 16 or 8) -> in-process.
     */
    static DmaSource* create(const std::string& inp);
};

#endif
