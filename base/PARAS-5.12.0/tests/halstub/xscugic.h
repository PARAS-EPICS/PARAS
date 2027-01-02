/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file xscugic.h
 * @brief Declarations only (no code) of the FreeRTOS/Xilinx BSP calls that
 *        Hal/HalZynqMP.cpp uses, so "make" can syntax-check that file on a host
 *        without the Xilinx BSP.
 */
#include <stdint.h>
#define XSCUGIC_MAX_NUM_INTR_INPUTS 192u
/** @brief Host stand-in for the GIC driver instance. */
typedef struct { int dummy; } XScuGic;
void XScuGic_SetPriorityTriggerType(XScuGic*, uint32_t, uint8_t, uint8_t);
