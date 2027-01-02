/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_AXI_DMA_H
#define PARAS_AXI_DMA_H
/**
 * @file AxiDma.h
 * @brief Xilinx AXI DMA 7.1 (PG021), simple (direct register) mode, on the
 *        PARAS HAL.
 *
 * Portable: the same code runs on the ZynqMP (zynqmp backend) and on a PC
 * against the AXI DMA model (sim backend, AxiDmaSim.cpp).
 *
 *   paras::axidma::Engine     the two channels: reset, interrupts, submit
 *   driver "axidma-loopback"  MM2S -> AXI4-Stream FIFO -> S2MM test driver
 *                             (the BZ10V2 design_2: axi_dma_0 +
 *                             axis_data_fifo, examples/hal/bz10v2-axidma)
 *
 * Board file:
 *   [axidma0]
 *   compatible       = xlnx,axi-dma-7.1
 *   regs             = 0x80000000 0x10000
 *   irq.mm2s         = 121          # mm2s_introut (pl_ps_irq0[0]); optional
 *   irq.s2mm         = 122          # s2mm_introut (pl_ps_irq0[1]); optional
 *   dma.length-width = 14           # c_sg_length_width (bytes per transfer < 2^14)
 *   dma.data-width   = 32           # stream width in bits; lengths and addresses align to it
 *   driver           = axidma-loopback dma0
 * Without irq.* keys the driver polls the status registers.
 */
#include "Hal.h"

#include <stdint.h>

namespace paras {
namespace axidma {

/** @brief Register offsets: MM2S at 0x00, S2MM at 0x30. */
enum Reg
{
    DMACR = 0x00, DMASR = 0x04, ADDR = 0x18, ADDR_MSB = 0x1C, LENGTH = 0x28,
    S2MM_OFFSET = 0x30,
    /* For the model: SA/DA sit at 0x18/0x48, LENGTH at 0x28/0x58. */
};

/** @brief DMACR */
const uint32_t CR_RS = 1u << 0;
const uint32_t CR_RESET = 1u << 2;
const uint32_t CR_IOC_IRQ_EN = 1u << 12;
const uint32_t CR_DLY_IRQ_EN = 1u << 13;
const uint32_t CR_ERR_IRQ_EN = 1u << 14;
/** @brief DMASR */
const uint32_t SR_HALTED = 1u << 0;
const uint32_t SR_IDLE = 1u << 1;
const uint32_t SR_INT_ERR = 1u << 4;
const uint32_t SR_SLV_ERR = 1u << 5;
const uint32_t SR_DEC_ERR = 1u << 6;
const uint32_t SR_IOC_IRQ = 1u << 12;
const uint32_t SR_DLY_IRQ = 1u << 13;
const uint32_t SR_ERR_IRQ = 1u << 14;
const uint32_t SR_ERRORS = SR_INT_ERR | SR_SLV_ERR | SR_DEC_ERR;
const uint32_t SR_IRQS = SR_IOC_IRQ | SR_DLY_IRQ | SR_ERR_IRQ;

/**
 * @brief The two channels of an AXI DMA: memory to stream (MM2S) and stream to
 *        memory (S2MM).
 */
enum Direction { MM2S = 0, S2MM = 1 };

/** @brief Text for a DMASR value: "idle", "halted", "DMADecErr" ... */
const char* statusText(uint32_t sr);

/**
 * @brief The registers of one AXI DMA (simple mode, no scatter-gather): reset,
 *        start, status and interrupt handling of both channels.
 */
class Engine
{
public:
    Engine(hal::Region* regs, uint32_t lengthWidth, uint32_t dataWidthBits);

    /**
     * @brief Soft reset (both channels), then run with the given interrupts.
     */
    bool reset(bool interrupts, uint32_t timeoutUs = 10000);
    /**
     * @brief Largest transfer in bytes (2^lengthWidth - 1, rounded down to the
     *        stream width).
     */
    uint32_t maxBytes() const { return maxBytes_; }
    /**
     * @brief The alignment of buffer addresses and lengths: the stream data
     *        width in bytes.
     */
    uint32_t alignBytes() const { return align_; }

    /**
     * @brief Program one transfer: address then LENGTH (the write that starts
     *        it).
     */
    bool submit(Direction d, uint64_t busAddress, uint32_t bytes);
    /** @brief The status register (DMASR) of channel `d`. */
    uint32_t status(Direction d) { return regs_->read32(base(d) + DMASR); }
    /**
     * @brief Read DMASR and acknowledge (write 1 to clear) its interrupt bits;
     *        returns what was read.
     *
     * Interrupt-handler safe.
     */
    uint32_t ackInterrupts(Direction d);
    /** @brief True when channel `d` is idle or halted. */
    bool idle(Direction d) { return (status(d) & (SR_IDLE | SR_HALTED)) != 0; }
    /** @brief S2MM: bytes actually received (LENGTH after completion). */
    uint32_t received() { return regs_->read32(base(S2MM) + LENGTH); }
    /** @brief The register region. */
    hal::Region* regs() const { return regs_; }

private:
    /**
     * @brief The register offset of channel `d` (S2MM registers start at 0x30).
     */
    static uint32_t base(Direction d) { return d == MM2S ? 0u : static_cast<uint32_t>(S2MM_OFFSET); }
    hal::Region* regs_;
    uint32_t maxBytes_, align_;
};

} // namespace axidma

/**
 * @brief Register the "axidma-loopback" driver type (DriverBuiltins.cpp calls
 *        it).
 */
void registerAxiDmaLoopback();

} // namespace paras

#endif
