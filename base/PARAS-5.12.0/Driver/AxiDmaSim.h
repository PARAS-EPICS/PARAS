/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_AXI_DMA_SIM_H
#define PARAS_AXI_DMA_SIM_H
/**
 * @file AxiDmaSim.h
 * @brief Sim model "axi-dma-loopback" (HAL sim backend): an AXI DMA 7.1 in
 *        simple mode whose MM2S stream loops through an AXI4-Stream data FIFO
 *        into S2MM, as in the BZ10V2 design_2. Register-accurate for what PG021
 *        specifies in simple mode: soft reset, RS/halted/idle, IOC and error
 *        interrupts (level, write-1-to-clear), DMAIntErr for zero/unaligned
 *        length or a packet longer than the S2MM buffer, DMADecErr for an
 *        address outside any DMA buffer, S2MM LENGTH = bytes received.
 *
 * The FIFO keeps its data over a DMA reset, as in the design (its reset is the
 * PL reset).
 *
 * Board keys:  sim.fifo = 1024 (words)  sim.mbps = 380 (stream MB/s)
 *              sim.fault = \<fault>[:\<count>]   (also axidmaSimInject())
 * Faults: decerr (MM2S address error), corrupt (one bit flipped in the
 * looped data), stall (S2MM never accepts: the transfer times out),
 * noirq (transfers complete but raise no interrupt). count: transfers
 * affected (default 1; 0 = all).
 */
#include <string>

namespace paras {

/** @brief Register the model (DriverBuiltins.cpp calls it in sim builds). */
void registerAxiDmaSimModel();

/**
 * @brief Inject a fault into the model of a board device; false if no such
 *        model.
 */
bool axidmaSimInject(const std::string& device, const std::string& fault, unsigned count = 1);

} // namespace paras

#endif
