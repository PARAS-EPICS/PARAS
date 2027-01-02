/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file xil_io.h
 * @brief Declarations only (no code) of the FreeRTOS/Xilinx BSP calls that
 *        Hal/HalZynqMP.cpp uses, so "make" can syntax-check that file on a host
 *        without the Xilinx BSP.
 */
#include <stdint.h>
typedef uintptr_t UINTPTR;
typedef intptr_t INTPTR;
uint32_t Xil_In32(UINTPTR);
void Xil_Out32(UINTPTR, uint32_t);
