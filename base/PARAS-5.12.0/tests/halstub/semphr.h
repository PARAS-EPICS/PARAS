/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file semphr.h
 * @brief Declarations only (no code) of the FreeRTOS/Xilinx BSP calls that
 *        Hal/HalZynqMP.cpp uses, so "make" can syntax-check that file on a host
 *        without the Xilinx BSP.
 */
#include "FreeRTOS.h"
SemaphoreHandle_t xSemaphoreCreateBinary(void);
void vSemaphoreDelete(SemaphoreHandle_t);
BaseType_t xSemaphoreGive(SemaphoreHandle_t);
BaseType_t xSemaphoreGiveFromISR(SemaphoreHandle_t, BaseType_t*);
BaseType_t xSemaphoreTake(SemaphoreHandle_t, TickType_t);
SemaphoreHandle_t xSemaphoreCreateMutex(void);
