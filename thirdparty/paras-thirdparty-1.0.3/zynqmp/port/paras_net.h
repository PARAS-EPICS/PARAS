/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file paras_net.h
 * @brief PARAS - FreeRTOS+TCP bring-up on the ZynqMP GEM
 */
#ifndef PARAS_NET_H
#define PARAS_NET_H

#include <stdint.h>
#include "FreeRTOS.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief The board's network settings: IPv4 address, mask, gateway, DNS and
 *        MAC.
 */
typedef struct
{
    uint8_t ucIP[ 4 ];
    uint8_t ucMask[ 4 ];
    uint8_t ucGateway[ 4 ];
    uint8_t ucDNS[ 4 ];
    uint8_t ucMAC[ 6 ];
} ParasNetConfig_t;

/**
 * @brief QEMU user-mode network (slirp) values: guest 10.0.3.15, host 10.0.3.2
 *        (QEMU net=10.0.3.0/24, see run-qemu.sh).
 *
 * For QEMU only - applications should call FreeRTOSNetworkInit(), which uses
 * the board's settings.
 */
#define PARAS_NET_QEMU_DEFAULTS                       \
    {                                                 \
        .ucIP      = { 10, 0, 3, 15 },                \
        .ucMask    = { 255, 255, 255, 0 },            \
        .ucGateway = { 10, 0, 3, 2 },                 \
        .ucDNS     = { 10, 0, 3, 3 },                 \
        .ucMAC     = { 0x00, 0x0A, 0x35, 0x00, 0x01, 0x02 } \
    }

/**
 * @brief Register the GEM and start the IP task.
 *
 * Call before vTaskStartScheduler().
 */
BaseType_t paras_net_start( const ParasNetConfig_t * pxCfg );

/**
 * @brief Start the network with the board's settings (PARAS_NET_* from
 *        bsp/\<board>/xparameters.h or the build).
 *
 * Returns 0 on success.
 */
int FreeRTOSNetworkInit( void );

/** @brief 1 when the interface is up. */
int FreeRTOSNetworkIsUp( void );

/** @brief Block until the interface is up (pdTRUE) or the timeout expires. */
BaseType_t paras_net_wait_up( TickType_t xTimeout );

#ifdef __cplusplus
}
#endif

#endif /* PARAS_NET_H */
