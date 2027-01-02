/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file paras_netlog.c
 * @brief PARAS - non-blocking FreeRTOS_printf for the network stack
 *
 * Why: FreeRTOS+TCP prints from its two most urgent tasks: the GEM handler
 * task ("emacps_handle_error: Receive buffer not available", priority
 * configMAX_PRIORITIES - 1) and the IP task ("Network buffers: N lowest N",
 * configMAX_PRIORITIES - 2). printf ends in outbyte(), which busy-waits on
 * the UART: 115200 baud is ~87 us per character, ~5 ms per line, spent
 * spinning at the top priorities. While those tasks spin, received frames
 * are not handed back to the GEM, the receive ring runs dry, the driver
 * prints again, and the IP task (printing each new buffer low) falls
 * further behind: under load (a GUI with hundreds of PVs) the network
 * collapses.
 *
 * Here FreeRTOS_printf only formats into a RAM ring (a few microseconds);
 * a low-priority task writes the ring to the console. If the ring is full,
 * messages are dropped and counted ("[net log: N messages dropped]").
 *
 * Task context only (FreeRTOS+TCP never prints from an interrupt).
 */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "FreeRTOS.h"
#include "task.h"

#define NETLOG_RING        8192U          /* bytes of pending text */
#define NETLOG_LINE        200U           /* longest single message */
#define NETLOG_STACK_WORDS ( configMINIMAL_STACK_SIZE * 2 )

static char cRing[ NETLOG_RING ];
static size_t xHead;                      /* next write */
static size_t xTail;                      /* next read */
static size_t xDropped;
static TaskHandle_t xLogTask;
static BaseType_t xLogTaskClaimed;    /* one caller creates the writer */

/**
 * @brief The writer task: prints the buffered log text, outside the IP task.
 */
static void prvLogTask( void * pvParameters )
{
    char cOut[ 128 ];

    ( void ) pvParameters;

    for( ; ; )
    {
        ulTaskNotifyTake( pdTRUE, pdMS_TO_TICKS( 500 ) );

        for( ; ; )
        {
            size_t n = 0;
            size_t xLost;

            taskENTER_CRITICAL();
            while( ( xTail != xHead ) && ( n < sizeof( cOut ) ) )
            {
                cOut[ n++ ] = cRing[ xTail ];
                xTail = ( xTail + 1U ) % NETLOG_RING;
            }
            xLost = xDropped;
            if( n == 0U )
            {
                xDropped = 0;
            }
            taskEXIT_CRITICAL();

            if( n == 0U )
            {
                if( xLost != 0U )
                {
                    printf( "[net log: %u messages dropped]\r\n", ( unsigned ) xLost );
                }
                break;
            }

            fwrite( cOut, 1, n, stdout );
        }

        fflush( stdout );
    }
}

void paras_net_printf( const char * pcFormat, ... )
{
    char cLine[ NETLOG_LINE ];
    va_list xArgs;
    int iLen;

    va_start( xArgs, pcFormat );
    iLen = vsnprintf( cLine, sizeof( cLine ), pcFormat, xArgs );
    va_end( xArgs );

    if( iLen <= 0 )
    {
        return;
    }

    if( ( size_t ) iLen >= sizeof( cLine ) )
    {
        iLen = ( int ) sizeof( cLine ) - 1;
    }

    BaseType_t xCreate = pdFALSE;

    taskENTER_CRITICAL();
    {
        const size_t xUsed = ( xHead + NETLOG_RING - xTail ) % NETLOG_RING;
        const size_t xFree = NETLOG_RING - 1U - xUsed;

        if( ( size_t ) iLen > xFree )
        {
            xDropped++;
        }
        else
        {
            int i;

            for( i = 0; i < iLen; i++ )
            {
                cRing[ xHead ] = cLine[ i ];
                xHead = ( xHead + 1U ) % NETLOG_RING;
            }
        }

        if( xLogTaskClaimed == pdFALSE )
        {
            xLogTaskClaimed = pdTRUE;
            xCreate = pdTRUE;
        }
    }
    taskEXIT_CRITICAL();

    if( xCreate != pdFALSE )
    {
        /* First message: start the writer (also fine before the scheduler). */
        xTaskCreate( prvLogTask, "netlog", NETLOG_STACK_WORDS, NULL, tskIDLE_PRIORITY + 1, &xLogTask );
    }
    else if( xLogTask != NULL )
    {
        xTaskNotifyGive( xLogTask );
    }
}
