/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file LlrfAcq.h
 * @brief Driver "llrf-acq": pulse acquisition of the LLRF core (LlrfRegs.h)
 *        through an AXI DMA S2MM channel.
 */
#ifndef LLRF_ACQ_H
#define LLRF_ACQ_H
/**
 * @brief Driver "llrf-acq": pulse acquisition of the LLRF core (LlrfRegs.h)
 *        through an AXI DMA S2MM channel.
 *
 *   pulse IRQ -> onPulse()      latch STATUS, clear it, wake the task
 *   task loop() -> acquire()    read registers, DMA the pulse, process it,
 *                               set the parameters, publish()
 *   publish()                   I/O Intr records of the changed parameters run
 *
 * Board file:
 *   [llrf0]
 *   compatible = example,llrf-acq-1.0
 *   regs       = 0xA0000000 0x10000
 *   irq.pulse  = 123
 *   dma        = llrfdma            # the AXI DMA device below
 *   driver     = llrf-acq llrf0
 *
 *   [llrfdma]
 *   compatible       = xlnx,axi-dma-7.1
 *   regs             = 0x80000000 0x10000
 *   irq.s2mm         = 122
 *   dma.length-width = 14
 *   dma.data-width   = 32
 *
 * Records: "\@llrf0 \<PARAM>" with DTYP "Driver" (llrfApp/Db/llrf.db).
 */
namespace llrf {

/**
 * @brief Register the driver type "llrf-acq" (and, in sim builds, the device
 *        models "llrf-core" and "llrf-dma").
 *
 * Call before the board file loads: llrfMain.cpp does it in the iocMain setup
 * function.
 */
void registerLlrfAcq();

#if defined(PARAS_HAL_BACKEND_SIM)
void registerLlrfSimModels();      ///< LlrfSim.cpp
#endif

} // namespace llrf

#endif
