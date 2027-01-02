/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file task.h
 * @brief Declarations only (no code) of the FreeRTOS/Xilinx BSP calls that
 *        Hal/HalZynqMP.cpp uses, so "make" can syntax-check that file on a host
 *        without the Xilinx BSP.
 */
#include "FreeRTOS.h"
TickType_t xTaskGetTickCount(void);
void vTaskDelay(TickType_t);
