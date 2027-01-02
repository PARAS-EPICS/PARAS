/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file tick_generic_timer.c
 * @brief PARAS - FreeRTOS tick and interrupt glue for ZynqMP Cortex-A53 (EL3)
 *
 * Replaces portZynqUltrascale.c from the Xilinx FreeRTOS BSP. The tick
 * comes from the ARM generic timer instead of a TTC, because:
 *   - it is part of the A53 core, so QEMU emulates it exactly;
 *   - it needs no PL/PS timer allocation on the BZ10V2.
 *
 * At EL3 the secure physical timer (CNTPS_*) is used, interrupt PPI 29.
 * The compare value is advanced by a fixed step each tick, so the tick
 * does not drift with interrupt latency.
 */
#include <stdio.h>
#include "FreeRTOS.h"
#include "task.h"
#include "xscugic.h"
#include "xil_printf.h"

/* Secure physical timer PPI (GIC interrupt ID) */
#ifndef PARAS_TICK_PPI
#define PARAS_TICK_PPI   29U
#endif

/**
 * @brief GIC driver instance; the Xilinx CA53 port.c references it by this
 *        name.
 */
XScuGic xInterruptController;

static uint64_t ullTickStep;   /* counter increments per RTOS tick */

/**
 * @brief Per-interrupt-ID counters, for bring-up diagnostics (read by the smoke
 *        test)
 */
volatile uint32_t ulParasIrqCount[ XSCUGIC_MAX_NUM_INTR_INPUTS ];

/** @brief The generic timer frequency (CNTFRQ_EL0). */
static inline uint64_t prvReadCntfrq( void )
{
    uint64_t v;
    __asm volatile ( "mrs %0, cntfrq_el0" : "=r" ( v ) );
    return v;
}

/** @brief The physical count (CNTPCT_EL0). */
static inline uint64_t prvReadCntpct( void )
{
    uint64_t v;
    __asm volatile ( "isb; mrs %0, cntpct_el0" : "=r" ( v ) :: "memory" );
    return v;
}

/** @brief The secure physical timer compare value. */
static inline uint64_t prvReadCval( void )
{
    uint64_t v;
    __asm volatile ( "mrs %0, cntps_cval_el1" : "=r" ( v ) );
    return v;
}

/** @brief Set the secure physical timer compare value. */
static inline void prvWriteCval( uint64_t v )
{
    __asm volatile ( "msr cntps_cval_el1, %0; isb" :: "r" ( v ) : "memory" );
}

/** @brief Set the secure physical timer control. */
static inline void prvWriteCtl( uint64_t v )
{
    __asm volatile ( "msr cntps_ctl_el1, %0; isb" :: "r" ( v ) : "memory" );
}

/**
 * @brief Called by the port (configSETUP_TICK_INTERRUPT) from
 *        xPortStartScheduler
 */
void FreeRTOS_SetupTickInterrupt( void )
{
    extern void FreeRTOS_Tick_Handler( void );
    const uint8_t ucLevelSensitive = 1;
    uint64_t ullFreq = prvReadCntfrq();

    configASSERT( ullFreq != 0 );
    ullTickStep = ullFreq / configTICK_RATE_HZ;

    prvWriteCtl( 0 );                                   /* timer off while configuring */
    prvWriteCval( prvReadCntpct() + ullTickStep );

    xPortInstallInterruptHandler( PARAS_TICK_PPI,
                                  ( Xil_InterruptHandler ) FreeRTOS_Tick_Handler,
                                  NULL );

    /* The tick must run at the lowest interrupt priority. */
    XScuGic_SetPriorityTriggerType( &xInterruptController, PARAS_TICK_PPI,
                                    portLOWEST_USABLE_INTERRUPT_PRIORITY << portPRIORITY_SHIFT,
                                    ucLevelSensitive );
    vPortEnableInterrupt( PARAS_TICK_PPI );

    prvWriteCtl( 1 );                                   /* ENABLE=1, IMASK=0 */
}

/** @brief Called by FreeRTOS_Tick_Handler (configCLEAR_TICK_INTERRUPT) */
void FreeRTOS_ClearTickInterrupt( void )
{
    uint64_t ullNext = prvReadCval() + ullTickStep;
    uint64_t ullNow = prvReadCntpct();

    /* If we fell far behind (debugger halt, host pause of QEMU), resync
     * instead of firing a burst of catch-up ticks. */
    if( ullNext <= ullNow )
    {
        ullNext = ullNow + ullTickStep;
    }

    prvWriteCval( ullNext );                            /* also clears ISTATUS */
    __asm volatile ( "dsb sy; isb sy" ::: "memory" );
}

/**
 * @brief Called from FreeRTOS_IRQ_Handler (portASM.S) with the GIC IAR value.
 */
void vApplicationIRQHandler( uint32_t ulICCIAR )
{
    extern XScuGic_Config XScuGic_ConfigTable[];
    static const XScuGic_VectorTableEntry * pxVectorTable =
        XScuGic_ConfigTable[ XPAR_SCUGIC_SINGLE_DEVICE_ID ].HandlerTable;
    uint32_t ulInterruptID = ulICCIAR & 0x3FFUL;

    if( ulInterruptID < XSCUGIC_MAX_NUM_INTR_INPUTS )
    {
        const XScuGic_VectorTableEntry * pxEntry = &pxVectorTable[ ulInterruptID ];

        ulParasIrqCount[ ulInterruptID ]++;

        if( pxEntry->Handler != NULL )
        {
            pxEntry->Handler( pxEntry->CallBackRef );
        }
    }
}

/* ---- Kernel hooks -------------------------------------------------------- */

/** @brief configASSERT failed: print where and stop. */
void vApplicationAssert( const char * pcFile, uint32_t ulLine )
{
    taskDISABLE_INTERRUPTS();
    xil_printf( "\r\n*** ASSERT %s:%lu\r\n", pcFile, ( unsigned long ) ulLine );

    for( ; ; )
    {
    }
}

/** @brief The FreeRTOS heap is exhausted: print it and stop. */
void vApplicationMallocFailedHook( void )
{
    taskDISABLE_INTERRUPTS();
    xil_printf( "\r\n*** FreeRTOS heap exhausted (configTOTAL_HEAP_SIZE)\r\n" );

    for( ; ; )
    {
    }
}

/** @brief A task overflowed its stack: print its name and stop. */
void vApplicationStackOverflowHook( TaskHandle_t xTask, char * pcTaskName )
{
    ( void ) xTask;
    taskDISABLE_INTERRUPTS();
    xil_printf( "\r\n*** Stack overflow in task '%s'\r\n", pcTaskName );

    for( ; ; )
    {
    }
}
