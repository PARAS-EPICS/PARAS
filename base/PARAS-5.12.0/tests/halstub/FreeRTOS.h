/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file FreeRTOS.h
 * @brief Minimal FreeRTOS/Xilinx declarations for `make check-hal`: a syntax
 *        and type check of Hal/HalZynqMP.cpp on a host without the aarch64
 *        toolchain.
 *
 * Signatures follow FreeRTOS-Kernel V11 (CA53 port) and Xilinx embeddedsw.
 */
#ifndef HALSTUB_FREERTOS_H
#define HALSTUB_FREERTOS_H
#include <stdint.h>
typedef long BaseType_t;
typedef uint64_t TickType_t;
typedef void* SemaphoreHandle_t;
#define pdPASS 1
#define pdTRUE 1
#define pdFALSE 0
#define portMAX_DELAY ((TickType_t)~0ull)
#define pdMS_TO_TICKS(ms) ((TickType_t)(((uint64_t)(ms) * 1000u) / 1000u))
#define configMAX_API_CALL_INTERRUPT_PRIORITY 18
#define portPRIORITY_SHIFT 3
typedef void (*XInterruptHandler)(void*);
BaseType_t xPortInstallInterruptHandler(uint8_t ucInterruptID, XInterruptHandler pxHandler, void* pvCallBackRef);
void vPortEnableInterrupt(uint8_t ucInterruptID);
void vPortDisableInterrupt(uint8_t ucInterruptID);
void vPortYieldFromIsr(BaseType_t);
TickType_t xTaskGetTickCountFromISR(void);
#define portYIELD_FROM_ISR(x) vPortYieldFromIsr(x)
#endif
