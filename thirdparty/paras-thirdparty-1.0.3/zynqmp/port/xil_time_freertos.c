/* SPDX-License-Identifier: LicenseRef-PARAS */
/*
 * PARAS - usleep()/sleep()/XTime_* for the FreeRTOS ZynqMP build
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

static inline u64 prvCounter( void )
{
    u64 v;
    __asm volatile ( "isb; mrs %0, cntpct_el0" : "=r" ( v ) :: "memory" );
    return v;
}

static inline u64 prvFrequency( void )
{
    u64 v;
    __asm volatile ( "mrs %0, cntfrq_el0" : "=r" ( v ) );
    return v;
}

static void prvBusyWaitUs( u64 ullMicroseconds )
{
    const u64 ullStart = prvCounter();
    const u64 ullTicks = ( prvFrequency() * ullMicroseconds ) / 1000000ULL;

    while( ( prvCounter() - ullStart ) < ullTicks )
    {
    }
}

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

void usleep( ULONG useconds )             { prvDelayUs( useconds ); }
void msleep( unsigned long mseconds )     { prvDelayUs( ( u64 ) mseconds * 1000ULL ); }
void sleep( u32 seconds )                 { prvDelayUs( ( u64 ) seconds * 1000000ULL ); }
int usleep_A53( unsigned long useconds )  { prvDelayUs( useconds ); return 0; }
unsigned sleep_A53( unsigned int seconds ){ prvDelayUs( ( u64 ) seconds * 1000000ULL ); return 0; }

void XTime_StartTimer( void )             { /* counter already running (FSBL / QEMU) */ }
void XTime_SetTime( XTime Xtime_Global )  { ( void ) Xtime_Global; }
void XTime_GetTime( XTime * Xtime_Global ){ *Xtime_Global = prvCounter(); }
