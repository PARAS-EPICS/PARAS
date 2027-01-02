/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file FreeRTOSNetworkSupport.h
 * @brief FreeRTOS network start-up for the POSIX simulator (FreeRTOS+TCP over
 *        libslirp): FreeRTOSNetworkInit() starts the stack;
 *        FreeRTOSNetworkIsUp() becomes true when FreeRTOS+TCP reports the
 *        network up (the IP address is assigned).
 *
 * Boards bring up Ethernet in their own BSP.
 */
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
