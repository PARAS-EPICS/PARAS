/* SPDX-License-Identifier: LicenseRef-PARAS */
#include "FreeRTOS.h"
SemaphoreHandle_t xSemaphoreCreateBinary(void);
void vSemaphoreDelete(SemaphoreHandle_t);
BaseType_t xSemaphoreGive(SemaphoreHandle_t);
BaseType_t xSemaphoreGiveFromISR(SemaphoreHandle_t, BaseType_t*);
BaseType_t xSemaphoreTake(SemaphoreHandle_t, TickType_t);
SemaphoreHandle_t xSemaphoreCreateMutex(void);
