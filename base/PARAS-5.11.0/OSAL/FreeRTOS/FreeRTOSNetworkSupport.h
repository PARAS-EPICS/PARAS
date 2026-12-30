/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef FREERTOS_NETWORK_SUPPORT_H
#define FREERTOS_NETWORK_SUPPORT_H

#ifdef __cplusplus
extern "C" {
#endif

int FreeRTOSNetworkInit(void);

int FreeRTOSNetworkIsUp(void);

#ifdef __cplusplus
}
#endif

#endif /* FREERTOS_NETWORK_SUPPORT_H */
