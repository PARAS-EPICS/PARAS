/* SPDX-License-Identifier: LicenseRef-PARAS */
#include <stdint.h>
#define XSCUGIC_MAX_NUM_INTR_INPUTS 192u
typedef struct { int dummy; } XScuGic;
void XScuGic_SetPriorityTriggerType(XScuGic*, uint32_t, uint8_t, uint8_t);
