/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file paras_fault.c
 * @brief PARAS - fault report for the FreeRTOS ZynqMP image
 *
 * Without this, a data abort, an undefined instruction or an SError ends in
 * the standalone BSP's default handler: an endless loop with interrupts
 * masked. The board then stops silently - no console, no ping.
 *
 * Here the exception prints what is needed to find the cause, then halts:
 *
 *   *** PARAS FAULT: synchronous exception (data abort, same EL) in task 'AxiDma'
 *       ESR_EL3 0x96000045  ELR_EL3 0x0000000000123abc  FAR_EL3 0x0000000080010000
 *       find the code: aarch64-none-elf-addr2line -f -C -e \<elf> 0x0000000000123abc
 *
 * ELR = the instruction that faulted, FAR = the address it touched.
 * Printing uses the UART directly (polled), so it works with interrupts off
 * and with the scheduler or the heap broken.
 *
 * paras_fault_init() is called by paras_start.cpp / paras_test_start.cpp
 * right after the console is up.
 */
#include "FreeRTOS.h"
#include "task.h"
#include "xil_exception.h"
#include "xil_printf.h"

/**
 * @brief Print a number in hex without printf (a fault may have broken the
 *        heap).
 */
static void prvHex( unsigned long long ullValue, int iDigits )
{
    static const char cHex[] = "0123456789abcdef";
    char cOut[ 19 ];
    int i;

    cOut[ 0 ] = '0';
    cOut[ 1 ] = 'x';
    for( i = 0; i < iDigits; i++ )
    {
        cOut[ 2 + i ] = cHex[ ( ullValue >> ( 4 * ( iDigits - 1 - i ) ) ) & 0xFu ];
    }
    cOut[ 2 + iDigits ] = '\0';
    xil_printf( "%s", cOut );
}

/**
 * @brief The exception class of ESR_EL1 in words (data abort, undefined
 *        instruction ...).
 */
static const char * prvClass( unsigned long long ullEsr )
{
    switch( ( ullEsr >> 26 ) & 0x3Fu )
    {
        case 0x00: return "unknown reason";
        case 0x0E: return "illegal execution state";
        case 0x15: return "SVC";
        case 0x17: return "SMC";
        case 0x18: return "system register access";
        case 0x20: return "instruction abort (lower EL)";
        case 0x21: return "instruction abort (bad code address)";
        case 0x22: return "PC alignment";
        case 0x24: return "data abort (lower EL)";
        case 0x25: return "data abort (bad data address)";
        case 0x26: return "SP alignment";
        case 0x2C: return "floating point";
        case 0x2F: return "SError";
        case 0x3C: return "BRK (breakpoint/assert)";
        default:   return "other";
    }
}

/**
 * @brief Least stack each task has ever had free.
 *
 * Task stacks come from the heap (heap_3), so a task that ran out of stack
 * overwrites the heap next to it, and the crash then shows up later in
 * malloc/free in some other task. A task at or near 0 here is the one to look
 * at.
 */
static void prvStackReport( void )
{
    #if ( configUSE_TRACE_FACILITY == 1 )
        static TaskStatus_t xTasks[ 48 ];
        UBaseType_t uxCount, ux;

        if( xTaskGetSchedulerState() == taskSCHEDULER_NOT_STARTED )
        {
            return;
        }

        uxCount = uxTaskGetSystemState( xTasks, sizeof( xTasks ) / sizeof( xTasks[ 0 ] ), NULL );
        xil_printf( "    task stacks, least ever free (bytes):\r\n" );

        for( ux = 0; ux < uxCount; ux++ )
        {
            unsigned long ulFree = ( unsigned long ) xTasks[ ux ].usStackHighWaterMark * sizeof( StackType_t );
            xil_printf( "      %-16s %8lu%s\r\n", xTasks[ ux ].pcTaskName, ulFree,
                        ulFree < 512UL ? "   <-- stack exhausted?" : "" );
        }
    #endif
}

/**
 * @brief On a CPU exception: print ESR, ELR (the faulting instruction), FAR
 *        (the faulting address), SPSR and the running task, then stop.
 *
 * This replaces a silent halt.
 */
static void prvReport( const char * pcWhat )
{
    unsigned long long ullEsr, ullElr, ullFar, ullSpsr;
    const char * pcTask = "(no task: before the scheduler or in an interrupt)";

    __asm volatile ( "mrs %0, esr_el3" : "=r" ( ullEsr ) );
    __asm volatile ( "mrs %0, elr_el3" : "=r" ( ullElr ) );
    __asm volatile ( "mrs %0, far_el3" : "=r" ( ullFar ) );
    __asm volatile ( "mrs %0, spsr_el3" : "=r" ( ullSpsr ) );

    if( xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED )
    {
        TaskHandle_t xTask = xTaskGetCurrentTaskHandle();
        if( xTask != NULL )
        {
            pcTask = pcTaskGetName( xTask );
        }
    }

    xil_printf( "\r\n\r\n*** PARAS FAULT: %s - %s, task '%s'\r\n", pcWhat, prvClass( ullEsr ), pcTask );
    xil_printf( "    ESR_EL3 " );
    prvHex( ullEsr, 8 );
    xil_printf( "  ELR_EL3 " );
    prvHex( ullElr, 16 );
    xil_printf( "  FAR_EL3 " );
    prvHex( ullFar, 16 );
    xil_printf( "  SPSR " );
    prvHex( ullSpsr, 8 );
    xil_printf( "\r\n    find the code: aarch64-none-elf-addr2line -f -C -e <the .elf in BOOT.BIN> " );
    prvHex( ullElr, 16 );
    xil_printf( "\r\n" );
    prvStackReport();
    xil_printf( "    halted (send this to the developer, then power-cycle)\r\n" );

    for( ; ; )
    {
    }
}

/**
 * @brief Exception handler: a synchronous exception (bad access, undefined
 *        instruction).
 *
 * Reports the fault.
 */
static void prvSync( void * pvData )
{
    ( void ) pvData;
    prvReport( "synchronous exception" );
}

/**
 * @brief Exception handler: an SError (asynchronous abort, typically an AXI
 *        slave that does not answer).
 *
 * Reports the fault.
 */
static void prvSError( void * pvData )
{
    ( void ) pvData;
    prvReport( "SError (asynchronous abort: bus error, e.g. an AXI slave that does not answer)" );
}

/**
 * @brief Install the exception handlers above, so a fault prints a report
 *        instead of hanging silently.
 */
void paras_fault_init( void )
{
    Xil_ExceptionRegisterHandler( XIL_EXCEPTION_ID_SYNC_INT, prvSync, NULL );
    Xil_ExceptionRegisterHandler( XIL_EXCEPTION_ID_SERROR_ABORT_INT, prvSError, NULL );
}
