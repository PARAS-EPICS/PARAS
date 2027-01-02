/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file newlib_lock_freertos.c
 * @brief PARAS - make newlib malloc() thread safe under FreeRTOS
 *
 * PARAS is C++: operator new -> malloc() is called from many tasks.
 * newlib calls __malloc_lock/__malloc_unlock around every heap change;
 * the toolchain default is a no-op on bare metal. Suspending the
 * scheduler is enough here because malloc is never called from an ISR.
 */
#include <reent.h>
#include "FreeRTOS.h"
#include "task.h"

/**
 * @brief newlib's malloc lock: suspends the scheduler once it runs (malloc is
 *        then safe from every task).
 */
void __malloc_lock( struct _reent * r )
{
    ( void ) r;

    if( xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED )
    {
        vTaskSuspendAll();
    }
}

/** @brief newlib's malloc unlock: resumes the scheduler. */
void __malloc_unlock( struct _reent * r )
{
    ( void ) r;

    if( xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED )
    {
        ( void ) xTaskResumeAll();
    }
}
