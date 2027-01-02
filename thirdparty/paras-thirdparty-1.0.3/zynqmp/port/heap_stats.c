/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file heap_stats.c
 * @brief PARAS - heap for heap_3 (pvPortMalloc -> newlib malloc): _sbrk() and
 *        statistics
 *
 * _sbrk() hands out the region the linker script reserves for the heap
 * (_heap_start .. _heap_end, PARAS_HEAP_SIZE). It replaces the standalone
 * BSP's _sbrk.c, whose definition is weak: a weak definition inside an
 * archive was not pulled in when newlib asked for _sbrk, and the PARAS link
 * failed with "undefined reference to `_sbrk'". The linker script also lists
 * _sbrk in EXTERN() so this object is always linked.
 *
 * heap_3 does not provide xPortGetFreeHeapSize() /
 * xPortGetMinimumEverFreeHeapSize(), but PARAS and FreeRTOS+TCP report them.
 * Here they are derived from newlib's mallinfo() and the heap region the
 * linker script reserves (_heap_start .. _heap_end, PARAS_HEAP_SIZE).
 *
 * "Minimum ever" is the lowest value seen by any call to either function,
 * not a true low-water mark; good enough for monitoring.
 */
#include <errno.h>
#include <malloc.h>
#include <stddef.h>
#include "FreeRTOS.h"

extern unsigned char _heap_start[];
extern unsigned char _heap_end[];

static size_t xMinimumEverFree = ( size_t ) -1;

/** @brief Called by newlib's malloc (through _sbrk_r) under __malloc_lock. */
void * _sbrk( ptrdiff_t incr )
{
    static unsigned char * pucBreak = NULL;
    unsigned char * pucPrev;

    if( pucBreak == NULL )
    {
        pucBreak = _heap_start;
    }

    if( ( incr > 0 ) && ( ( size_t ) incr > ( size_t ) ( _heap_end - pucBreak ) ) )
    {
        errno = ENOMEM;
        return ( void * ) -1;
    }

    if( ( incr < 0 ) && ( ( size_t ) ( -incr ) > ( size_t ) ( pucBreak - _heap_start ) ) )
    {
        errno = EINVAL;
        return ( void * ) -1;
    }

    pucPrev = pucBreak;
    pucBreak += incr;
    return pucPrev;
}

/**
 * @brief FreeRTOS API: the free heap (between the break and the heap end) in
 *        bytes.
 */
size_t xPortGetFreeHeapSize( void )
{
    const size_t xTotal = ( size_t ) ( _heap_end - _heap_start );
    struct mallinfo mi;
    size_t xUsed;
    size_t xFree;

    mi = mallinfo();   /* takes __malloc_lock (port/newlib_lock_freertos.c) */

    /* arena = memory obtained from sbrk; fordblks = free inside it */
    xUsed = ( size_t ) mi.arena - ( size_t ) mi.fordblks;
    xFree = ( xUsed < xTotal ) ? ( xTotal - xUsed ) : 0;

    if( xFree < xMinimumEverFree )
    {
        xMinimumEverFree = xFree;
    }

    return xFree;
}

/** @brief FreeRTOS API: the smallest free heap seen, in bytes. */
size_t xPortGetMinimumEverFreeHeapSize( void )
{
    ( void ) xPortGetFreeHeapSize();
    return xMinimumEverFree;
}
