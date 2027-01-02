/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file paras_net.c
 * @brief PARAS - FreeRTOS+TCP bring-up on the ZynqMP GEM
 *
 * paras_net_start() registers the GEM with FreeRTOS+TCP, gives it a static
 * IPv4 end-point and starts the IP task. paras_net_wait_up() blocks until
 * the network-up event, so PARAS never opens sockets on a dead interface.
 *
 * Also provides the application hooks FreeRTOS+TCP requires, and the PARAS
 * network API (FreeRTOSNetworkInit / FreeRTOSNetworkIsUp), which on the
 * ZynqMP replaces OSAL/FreeRTOS/FreeRTOSNetworkSupport.c (libslirp).
 */
#include <stdio.h>
#include <stdint.h>
#include "FreeRTOS.h"
#include "task.h"
#include "event_groups.h"
#include "FreeRTOS_IP.h"
#include "FreeRTOS_Routing.h"
#include "paras_net.h"
#include "xparameters.h"   /* board network defaults (PARAS_NET_*) */

/** @brief Provided by the xilinx_ultrascale NetworkInterface.c */
extern NetworkInterface_t * pxUltrascale_FillInterfaceDescriptor( BaseType_t xEMACIndex,
                                                                   NetworkInterface_t * pxInterface );

static NetworkInterface_t xInterface;
static NetworkEndPoint_t xEndPoint;
static EventGroupHandle_t xNetEvents;
static volatile int xNetUp;
#define NET_UP_BIT    ( 1U << 0 )

BaseType_t paras_net_start( const ParasNetConfig_t * pxCfg )
{
    xNetEvents = xEventGroupCreate();
    configASSERT( xNetEvents != NULL );

    /* EMAC index 0 = the GEM described as XPAR_XEMACPS_0 in xparameters.h */
    pxUltrascale_FillInterfaceDescriptor( 0, &xInterface );

    FreeRTOS_FillEndPoint( &xInterface, &xEndPoint,
                           pxCfg->ucIP, pxCfg->ucMask, pxCfg->ucGateway,
                           pxCfg->ucDNS, pxCfg->ucMAC );

    return FreeRTOS_IPInit_Multi();
}

BaseType_t paras_net_wait_up( TickType_t xTimeout )
{
    EventBits_t uxBits = xEventGroupWaitBits( xNetEvents, NET_UP_BIT,
                                              pdFALSE, pdTRUE, xTimeout );

    return ( uxBits & NET_UP_BIT ) ? pdTRUE : pdFALSE;
}

/* ---- FreeRTOS+TCP hooks --------------------------------------------------- */

/**
 * @brief FreeRTOS+TCP: network up or down; sets or clears the network-up event.
 */
void vApplicationIPNetworkEventHook_Multi( eIPCallbackEvent_t eNetworkEvent,
                                           struct xNetworkEndPoint * pxEndPoint )
{
    if( eNetworkEvent == eNetworkUp )
    {
        char cIP[ 16 ];

        FreeRTOS_inet_ntoa( pxEndPoint->ipv4_settings.ulIPAddress, cIP );
        printf( "PARAS: network up, IP %s\r\n", cIP );
        xNetUp = 1;
        xEventGroupSetBits( xNetEvents, NET_UP_BIT );
    }
    else
    {
        printf( "PARAS: network down\r\n" );
        xNetUp = 0;
        xEventGroupClearBits( xNetEvents, NET_UP_BIT );
    }
}

/**
 * @brief Pseudo-random numbers from the generic timer.
 *
 * Good enough for TCP ISNs / port numbers on a private control network; NOT
 * cryptographically strong.
 */
static uint64_t prvNextRandom( void )
{
    static uint64_t ullState;
    uint64_t ullCnt;

    __asm volatile ( "mrs %0, cntpct_el0" : "=r" ( ullCnt ) );
    ullState ^= ullCnt + 0x9E3779B97F4A7C15ULL;
    ullState ^= ullState << 13;
    ullState ^= ullState >> 7;
    ullState ^= ullState << 17;
    return ullState;
}

/**
 * @brief FreeRTOS+TCP: a random number (timer-based; not cryptographically
 *        strong).
 */
BaseType_t xApplicationGetRandomNumber( uint32_t * pulNumber )
{
    *pulNumber = ( uint32_t ) prvNextRandom();
    return pdTRUE;
}

/**
 * @brief FreeRTOS+TCP: the initial TCP sequence number of a connection
 *        (timer-based).
 */
uint32_t ulApplicationGetNextSequenceNumber( uint32_t ulSourceAddress,
                                             uint16_t usSourcePort,
                                             uint32_t ulDestinationAddress,
                                             uint16_t usDestinationPort )
{
    ( void ) ulSourceAddress;
    ( void ) usSourcePort;
    ( void ) ulDestinationAddress;
    ( void ) usDestinationPort;
    return ( uint32_t ) prvNextRandom();
}

/* ---- PARAS network API (OSAL/FreeRTOS/FreeRTOSNetworkSupport.h) ------------
 *
 * Address settings: board defaults from bsp/<board>/xparameters.h (the values
 * below are only a last fallback), overridable at build time, e.g.
 *   -DPARAS_NET_IP=10,0,0,5 -DPARAS_NET_MASK=255,255,255,0 -DPARAS_NET_GW=10,0,0,1
 *   -DPARAS_NET_MAC=0x00,0x0A,0x35,0x00,0x01,0x05
 */
#ifndef PARAS_NET_IP
#define PARAS_NET_IP      10, 0, 3, 15
#endif
#ifndef PARAS_NET_MASK
#define PARAS_NET_MASK    255, 255, 255, 0
#endif
#ifndef PARAS_NET_GW
#define PARAS_NET_GW      10, 0, 3, 2
#endif
#ifndef PARAS_NET_DNS
#define PARAS_NET_DNS     10, 0, 3, 3
#endif
#ifndef PARAS_NET_MAC
#define PARAS_NET_MAC     0x00, 0x0A, 0x35, 0x00, 0x01, 0x02
#endif

int FreeRTOSNetworkInit( void )
{
    static const ParasNetConfig_t xCfg =
    {
        .ucIP      = { PARAS_NET_IP },
        .ucMask    = { PARAS_NET_MASK },
        .ucGateway = { PARAS_NET_GW },
        .ucDNS     = { PARAS_NET_DNS },
        .ucMAC     = { PARAS_NET_MAC }
    };

    return ( paras_net_start( &xCfg ) == pdPASS ) ? 0 : -1;
}

int FreeRTOSNetworkIsUp( void )
{
    return xNetUp;
}
