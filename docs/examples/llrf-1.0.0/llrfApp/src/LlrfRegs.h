/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef LLRF_REGS_H
#define LLRF_REGS_H
/**
 * @file LlrfRegs.h
 * @brief Register map of the LLRF acquisition core in the FPGA ("llrf-acq
 *        1.0").
 *
 * This is the EXAMPLE core of the llrfApp tutorial. Replace the offsets and
 * bits with the ones of your own design (Vivado: the core's register
 * document, or its AXI4-Lite slave HDL).
 *
 * Data path: on each trigger the core captures SAMPLES I/Q samples into its
 * AXI4-Stream FIFO and raises the "pulse" interrupt. The FIFO feeds the S2MM
 * channel of an AXI DMA (simple mode); the driver programs one S2MM transfer
 * per pulse. One stream word = one sample: I in bits 15..0, Q in 31..16,
 * both signed 16 bit.
 */
#include <stdint.h>

namespace llrf {

/**
 * @brief Background: an LLRF (low-level RF) system measures the RF field in a
 *        cavity.
 *
 * The digitised signal is mixed down to two components, I (in-phase) and Q
 * (quadrature); together they give amplitude and phase, which is what the
 * operator controls. "AXI4-Lite" is the bus the CPU uses to reach these
 * registers; "AXI4-Stream" carries the samples; "S2MM" (stream to
 * memory-mapped) is the DMA direction that writes the stream into the
 * processor's memory.
 */
enum Reg : uint32_t
{
    REG_ID            = 0x00,   ///< RO  0x4C524631 ("LRF1")
    REG_CTRL          = 0x04,   ///< RW  CTRL_* bits
    REG_STATUS        = 0x08,   ///< R/W1C  ST_* bits; ST_PULSE drives the interrupt
    REG_PULSE_CNT     = 0x0C,   ///< RO  triggers since reset (also the ones dropped)
    REG_SAMPLES       = 0x10,   ///< RW  samples per pulse, for the next pulses
    REG_PULSE_SAMPLES = 0x14,   ///< RO  samples of the pulse waiting in the FIFO
    REG_TRIG_PERIOD   = 0x18,   ///< RW  internal trigger period, microseconds (0: external)
    REG_AMP_SP        = 0x1C,   ///< RW  amplitude setpoint, 0..65535 = 0..full scale
    REG_PHASE_SP      = 0x20,   ///< RW  phase setpoint, 0..65535 = 0..360 degrees
};

const uint32_t ID_VALUE = 0x4C524631u;

const uint32_t CTRL_RUN    = 1u << 0;   ///< accept triggers
const uint32_t CTRL_IRQ_EN = 1u << 1;   ///< ST_PULSE raises the interrupt

const uint32_t ST_PULSE    = 1u << 0;   ///< a pulse is in the FIFO
const uint32_t ST_OVERFLOW = 1u << 1;   ///< a trigger came while the FIFO was full: pulse dropped

const uint32_t MAX_SAMPLES = 4095;      ///< FIFO depth (and 14-bit DMA length / 4)

} // namespace llrf

#endif
