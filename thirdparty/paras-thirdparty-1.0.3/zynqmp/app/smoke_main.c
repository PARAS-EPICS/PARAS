/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file smoke_main.c
 * @brief PARAS - FreeRTOS + FreeRTOS+TCP smoke test for ZynqMP (QEMU first)
 *
 * Proves the platform before PARAS goes on it:
 *   1. boot banner on UART0            -> startup, MMU, console OK
 *   2. "tick" line every 5 s           -> generic-timer tick rate correct
 *                                         (compare with a wall clock)
 *   3. "network up, IP 10.0.3.15"      -> GEM driver + FreeRTOS+TCP OK
 *   4. TCP echo on port 7              -> sockets OK
 *        host:  nc localhost 7007   (forwarded by scripts/run-qemu.sh)
 */
#include <stdio.h>
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "FreeRTOS_IP.h"
#include "FreeRTOS_Sockets.h"
#include "paras_net.h"
#include "xparameters.h"
#include "xil_io.h"
#include "xemacps_hw.h"
#include "NetworkBufferManagement.h"
#include <malloc.h>

extern void paras_console_init( void );
extern volatile uint32_t ulParasIrqCount[];

/** @brief GEM interrupt ID on ZynqMP: SPI 57/59/61/63 for GEM0..3 (+32) */
#define GEM_IRQ_ID    ( 89U + 2U * PARAS_GEM_INDEX )

/* Bring-up diagnostics: GEM registers, interrupt counts, descriptor rings.
 * Build with -DSMOKE_GEM_DUMP=1 to print them with every tick line. */
#ifndef SMOKE_GEM_DUMP
#define SMOKE_GEM_DUMP    0
#endif

/** @brief Print the GEM registers and interrupt counts. */
static void prvDumpGem( void )
{
    if( !SMOKE_GEM_DUMP )
    {
        return;
    }

    const UINTPTR b = XPAR_XEMACPS_0_BASEADDR;

#define R( off )    ( ( unsigned long ) Xil_In32( b + ( off ) ) )
    printf( "GEM%d @%08lx NWCTRL=%08lx NWCFG=%08lx DMACR=%08lx\r\n",
            PARAS_GEM_INDEX, ( unsigned long ) b,
            R( XEMACPS_NWCTRL_OFFSET ), R( XEMACPS_NWCFG_OFFSET ), R( XEMACPS_DMACR_OFFSET ) );
    printf( "  TXSR=%08lx RXSR=%08lx ISR=%08lx IMR=%08lx Q1ISR=%08lx\r\n",
            R( XEMACPS_TXSR_OFFSET ), R( XEMACPS_RXSR_OFFSET ), R( XEMACPS_ISR_OFFSET ),
            R( XEMACPS_IMR_OFFSET ), R( XEMACPS_INTQ1_STS_OFFSET ) );
    printf( "  TXQ0=%08lx TXQ1=%08lx RXQ0=%08lx RXQ1=%08lx TXQhi=%08lx RXQhi=%08lx\r\n",
            R( XEMACPS_TXQBASE_OFFSET ), R( XEMACPS_TXQ1BASE_OFFSET ),
            R( XEMACPS_RXQBASE_OFFSET ), R( XEMACPS_RXQ1BASE_OFFSET ),
            R( XEMACPS_MSBBUF_TXQBASE_OFFSET ), R( XEMACPS_MSBBUF_RXQBASE_OFFSET ) );
    printf( "  frames tx=%lu rx=%lu | IRQ tick(29)=%lu gem(%u)=%lu | free netbufs=%lu\r\n",
            R( XEMACPS_TXCNT_OFFSET ), R( XEMACPS_RXCNT_OFFSET ),
            ( unsigned long ) ulParasIrqCount[ 29 ], GEM_IRQ_ID,
            ( unsigned long ) ulParasIrqCount[ GEM_IRQ_ID ],
            ( unsigned long ) uxGetNumberOfFreeNetworkBuffers() );

    /* Descriptor rings as the GEM sees them: word0 = address|flags, word1 = status */
    {
        const volatile uint32_t * rx  = ( const volatile uint32_t * ) ( UINTPTR ) R( XEMACPS_RXQBASE_OFFSET );
        const volatile uint32_t * rxt = ( const volatile uint32_t * ) ( UINTPTR ) R( XEMACPS_RXQ1BASE_OFFSET );
        const volatile uint32_t * tx  = ( const volatile uint32_t * ) ( UINTPTR ) R( XEMACPS_TXQ1BASE_OFFSET );
        const volatile uint32_t * txt = ( const volatile uint32_t * ) ( UINTPTR ) R( XEMACPS_TXQBASE_OFFSET );
        int i;

        printf( "  RXring:" );
        for( i = 0; i < 4; i++ )
        {
            printf( " [%d]%08lx/%08lx", i, ( unsigned long ) rx[ 4 * i ], ( unsigned long ) rx[ 4 * i + 1 ] );
        }
        printf( "\r\n  RXterm %08lx/%08lx  TXterm %08lx/%08lx\r\n",
                ( unsigned long ) rxt[ 0 ], ( unsigned long ) rxt[ 1 ],
                ( unsigned long ) txt[ 0 ], ( unsigned long ) txt[ 1 ] );
        printf( "  TXring:" );
        for( i = 0; i < 2; i++ )
        {
            printf( " [%d]%08lx/%08lx", i, ( unsigned long ) tx[ 4 * i ], ( unsigned long ) tx[ 4 * i + 1 ] );
        }
        printf( "\r\n" );
    }
#undef R
}

/** @brief Every 5 s: tick count, heap in use and the GEM state. */
static void prvHeartbeatTask( void * pv )
{
    ( void ) pv;
    TickType_t xLast = xTaskGetTickCount();

    for( ; ; )
    {
        vTaskDelayUntil( &xLast, pdMS_TO_TICKS( 5000 ) );
        struct mallinfo mi = mallinfo();

        printf( "tick %lu (expect +5000 every 5 s), heap in use %lu bytes\r\n",
                ( unsigned long ) xTaskGetTickCount(),
                ( unsigned long ) mi.uordblks );
        prvDumpGem();
    }
}

/** @brief A TCP echo server, once the network is up. */
static void prvEchoTask( void * pv )
{
    ( void ) pv;
    static char cBuf[ 1460 ];
    struct freertos_sockaddr xAddr;
    Socket_t xListen, xClient;

    /* Keep waiting: the PHY may need several autonegotiation rounds
     * (cable plugged in late, slow switch). */
    while( paras_net_wait_up( pdMS_TO_TICKS( 30000 ) ) != pdTRUE )
    {
        printf( "SMOKE: network not up yet - still waiting (check cable/switch)\r\n" );
    }

    xListen = FreeRTOS_socket( FREERTOS_AF_INET, FREERTOS_SOCK_STREAM, FREERTOS_IPPROTO_TCP );
    configASSERT( xListen != FREERTOS_INVALID_SOCKET );

    memset( &xAddr, 0, sizeof( xAddr ) );
    xAddr.sin_family = FREERTOS_AF_INET;
    xAddr.sin_port = FreeRTOS_htons( 7 );
    FreeRTOS_bind( xListen, &xAddr, sizeof( xAddr ) );
    FreeRTOS_listen( xListen, 2 );
    printf( "SMOKE: TCP echo listening on port 7\r\n" );

    for( ; ; )
    {
        socklen_t xLen = sizeof( xAddr );
        BaseType_t xRx;

        xClient = FreeRTOS_accept( xListen, &xAddr, &xLen );

        if( xClient == FREERTOS_INVALID_SOCKET )
        {
            continue;
        }

        printf( "SMOKE: client connected\r\n" );

        while( ( xRx = FreeRTOS_recv( xClient, cBuf, sizeof( cBuf ), 0 ) ) > 0 )
        {
            FreeRTOS_send( xClient, cBuf, ( size_t ) xRx, 0 );
        }

        FreeRTOS_shutdown( xClient, FREERTOS_SHUT_RDWR );
        FreeRTOS_closesocket( xClient );
        printf( "SMOKE: client closed\r\n" );
    }
}

/**
 * @brief The smoke test: console, network and the heartbeat and echo tasks.
 */
int main( void )
{
    paras_console_init();
    printf( "\r\n=== PARAS smoke test: FreeRTOS %s + FreeRTOS+TCP on ZynqMP A53 ===\r\n",
            tskKERNEL_VERSION_NUMBER );

    /* Same network set-up as the PARAS IOC: the board's address from
     * bsp/<board>/xparameters.h, or NET_IP=... given to build.sh. */
    configASSERT( FreeRTOSNetworkInit() == 0 );

    xTaskCreate( prvHeartbeatTask, "heartbeat", configMINIMAL_STACK_SIZE * 2, NULL,
                 tskIDLE_PRIORITY + 1, NULL );
    xTaskCreate( prvEchoTask, "echo", configMINIMAL_STACK_SIZE * 8, NULL,
                 tskIDLE_PRIORITY + 2, NULL );

    vTaskStartScheduler();

    printf( "vTaskStartScheduler returned - out of heap?\r\n" );
    for( ; ; )
    {
    }
}
