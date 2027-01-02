/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file xil_cache.h
 * @brief Declarations only (no code) of the FreeRTOS/Xilinx BSP calls that
 *        Hal/HalZynqMP.cpp uses, so "make" can syntax-check that file on a host
 *        without the Xilinx BSP.
 */
#include "xil_io.h"
void Xil_DCacheFlushRange(INTPTR, INTPTR);
void Xil_DCacheInvalidateRange(INTPTR, INTPTR);
