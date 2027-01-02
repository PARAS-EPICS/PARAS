// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file paras_test_start.cpp
 * @brief PARAS - start-up for a driver bring-up program on the ZynqMP (make ...
 *
 * ZYNQMP_TEST_SRC=my_test.cpp zynqmp-bootbin, docs/HAL.md section 7)
 *
 * The test program is an ordinary main(), compiled with
 * -Dmain=paras_test_main so the same file also builds and runs on a PC
 * (HAL sim backend). Here it runs as one FreeRTOS task, "drvtest", because
 * HAL events, OSAL sleeps and timeouts need the scheduler:
 *
 *   drvtest   PARAS_TEST_PRIORITY (default 25, the priority of a driver's
 *             acquisition task in the IOC image)
 *   Tmr Svc   FreeRTOS timer daemon
 *   IDLE      FreeRTOS idle task
 *
 * No network, no IOC: the console (UART0, PuTTY) is the only output.
 * argv[1] is PARAS_TEST_ARGS (default "/paras/board.hal", the board file put
 * in the image with ZYNQMP_ROOTFS_BOARD=...).
 */
#include <cstdio>

extern "C" {
#include "FreeRTOS.h"
#include "task.h"
void paras_console_init( void );
void paras_fault_init( void );
}

#ifndef PARAS_TEST_PRIORITY
#define PARAS_TEST_PRIORITY      25
#endif
#if ( PARAS_TEST_PRIORITY < 1 ) || ( PARAS_TEST_PRIORITY >= configMAX_PRIORITIES )
#error "ZYNQMP_TEST_PRIORITY must be 1 .. configMAX_PRIORITIES-1 (31)"
#endif
#ifndef PARAS_TEST_STACK_WORDS
#define PARAS_TEST_STACK_WORDS   16384      /* 128 KiB on the A53 (8-byte words) */
#endif
#ifndef PARAS_TEST_ARGS
#define PARAS_TEST_ARGS          "/paras/board.hal"
#endif

int paras_test_main( int argc, char ** argv );

/** @brief The driver test task: runs the test with PARAS_TEST_ARGS. */
static void prvTestTask( void * pvParameters )
{
    static char a0[] = "drvtest";
    static char a1[] = PARAS_TEST_ARGS;
    static char * argv[] = { a0, a1, nullptr };
    int rc;

    ( void ) pvParameters;
    rc = paras_test_main( 2, argv );
    std::printf( "\r\ndrvtest: main returned %d -> %s\r\n", rc, rc == 0 ? "PASS" : "FAIL" );
    std::fflush( stdout );

    /* Nothing else to do: keep the result on the console. */
    vTaskSuspend( nullptr );
}

/**
 * @brief Driver test image entry: console, fault reporting, the test task, the
 *        scheduler.
 */
int main( void )
{
    paras_console_init();
    paras_fault_init();          /* faults print ESR/ELR/FAR instead of a silent halt */
    std::printf( "\r\n=== PARAS driver test on FreeRTOS %s / ZynqMP Cortex-A53 ===\r\n",
                 tskKERNEL_VERSION_NUMBER );
    std::printf( "task drvtest, priority %d, argument %s\r\n", PARAS_TEST_PRIORITY, PARAS_TEST_ARGS );

    if( xTaskCreate( prvTestTask, "drvtest", PARAS_TEST_STACK_WORDS, nullptr,
                     PARAS_TEST_PRIORITY, nullptr ) != pdPASS )
    {
        std::printf( "drvtest: cannot create the task (heap)\r\n" );
    }
    else
    {
        vTaskStartScheduler();
        std::printf( "drvtest: the scheduler returned\r\n" );
    }

    for( ; ; )
    {
    }
}
