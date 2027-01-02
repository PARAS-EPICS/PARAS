/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file xil_time_freertos.c
 * @brief PARAS - usleep()/sleep()/XTime_* for the FreeRTOS ZynqMP build
 *
 * Replaces sleep.c, xtime_l.c and xil_sleepcommon.c from the standalone BSP.
 * Those enable the system counter through IOU_SCNTRS (0xFF260000) on every
 * call; QEMU does not model that block, and on the real board the FSBL has
 * already enabled the counter. Here time is read straight from CNTPCT_EL0.
 *
 * Once the scheduler runs, delays of a tick or longer block the task
 * (vTaskDelay) instead of spinning, so drivers that call usleep() during
 * PHY negotiation do not starve other tasks.
 */
#include "FreeRTOS.h"
#include "task.h"
#include "xil_types.h"
#include "xtime_l.h"
#include "sleep.h"

/** @brief The physical count. */
static inline u64 prvCounter( void )
{
    u64 v;
    __asm volatile ( "isb; mrs %0, cntpct_el0" : "=r" ( v ) :: "memory" );
    return v;
}

/** @brief The counter frequency. */
static inline u64 prvFrequency( void )
{
    u64 v;
    __asm volatile ( "mrs %0, cntfrq_el0" : "=r" ( v ) );
    return v;
}

/** @brief Spin for `ullMicroseconds`. */
static void prvBusyWaitUs( u64 ullMicroseconds )
{
    const u64 ullStart = prvCounter();
    const u64 ullTicks = ( prvFrequency() * ullMicroseconds ) / 1000000ULL;

    while( ( prvCounter() - ullStart ) < ullTicks )
    {
    }
}

/**
 * @brief Wait `ullMicroseconds`: a task delay (rounded up) once the scheduler
 *        runs and the time is at least a tick, else a busy wait.
 */
static void prvDelayUs( u64 ullMicroseconds )
{
    const u64 ullTickUs = 1000000ULL / configTICK_RATE_HZ;

    if( ( xTaskGetSchedulerState() == taskSCHEDULER_RUNNING ) &&
        ( ullMicroseconds >= ullTickUs ) )
    {
        /* Round up so we never sleep shorter than asked. */
        vTaskDelay( ( TickType_t ) ( ( ullMicroseconds + ullTickUs - 1 ) / ullTickUs ) );
    }
    else
    {
        prvBusyWaitUs( ullMicroseconds );
    }
}

/** @brief Xilinx API: sleep in microseconds. */
void usleep( ULONG useconds )             { prvDelayUs( useconds ); }
/** @brief Xilinx API: sleep in milliseconds. */
void msleep( unsigned long mseconds )     { prvDelayUs( ( u64 ) mseconds * 1000ULL ); }
/** @brief Xilinx API: sleep in seconds. */
void sleep( u32 seconds )                 { prvDelayUs( ( u64 ) seconds * 1000000ULL ); }
/** @brief Xilinx API (A53): sleep in microseconds. */
int usleep_A53( unsigned long useconds )  { prvDelayUs( useconds ); return 0; }
/** @brief Xilinx API (A53): sleep in seconds. */
unsigned sleep_A53( unsigned int seconds ){ prvDelayUs( ( u64 ) seconds * 1000000ULL ); return 0; }

/** @brief Xilinx API: nothing to do (the counter already runs). */
void XTime_StartTimer( void )             { /* counter already running (FSBL / QEMU) */ }
/** @brief Xilinx API: ignored (the counter cannot be set). */
void XTime_SetTime( XTime Xtime_Global )  { ( void ) Xtime_Global; }
/** @brief Xilinx API: the physical count. */
void XTime_GetTime( XTime * Xtime_Global ){ *Xtime_Global = prvCounter(); }
