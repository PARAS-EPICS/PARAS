/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef OSAL_ZEPHYR_H_
#define OSAL_ZEPHYR_H_

/**
 * @file OSALZephyr.h
 * @brief Internal helpers shared by the Zephyr OSAL files.
 *
 * Not part of the OSAL API; include only from the OSAL Zephyr source files.
 *
 * Zephyr blocks a thread inside the kernel for every wait (k_sem, k_mutex,
 * socket calls), so, as on RTEMS, the OSAL maps straight onto kernel objects
 * and nothing is polled. One exception: the socket backend waits for data in
 * short poll() slices, because zsock_shutdown() has no effect in Zephyr and
 * PARAS needs shutdown() from another task to end a blocked receive
 * (OSALSocketZephyr.cpp).
 *
 * Settings come from the application's Kconfig (CONFIG_PARAS_ZEPHYR_*, see
 * Demo/PVAServerDemo/zephyr/Kconfig) when it defines them, otherwise from
 * the defaults below; a -D on the compiler command line overrides both.
 *
 * Priorities: Zephyr preemptible threads use 0 ..
 * CONFIG_NUM_PREEMPT_PRIORITIES-1,
 * lower numbers run first. Cooperative threads (negative priorities) are
 * above all of them; the network stack's RX/TX threads are cooperative by
 * default (CONFIG_NET_TC_THREAD_COOPERATIVE), so record processing can never
 * starve the stack. PARAS tasks are always preemptible.
 */

#include <zephyr/kernel.h>
#include <stdint.h>

/* ---- Priorities (OSALTask.h: PARAS 99 .. 0 map onto HIGHEST .. LOWEST) -- */

#ifndef PARAS_ZEPHYR_PRIO_HIGHEST
#  ifdef CONFIG_PARAS_ZEPHYR_PRIO_HIGHEST
#    define PARAS_ZEPHYR_PRIO_HIGHEST CONFIG_PARAS_ZEPHYR_PRIO_HIGHEST
#  else
#    define PARAS_ZEPHYR_PRIO_HIGHEST 2
#  endif
#endif

#ifndef PARAS_ZEPHYR_PRIO_LOWEST
#  ifdef CONFIG_PARAS_ZEPHYR_PRIO_LOWEST
#    define PARAS_ZEPHYR_PRIO_LOWEST CONFIG_PARAS_ZEPHYR_PRIO_LOWEST
#  else
     /**
      * @brief The lowest an application thread may use (the idle thread is
      *        below).
      */
#    define PARAS_ZEPHYR_PRIO_LOWEST K_LOWEST_APPLICATION_THREAD_PRIO
#  endif
#endif

/* kTaskPriorityDefault: the priority of a task created without one. */
#ifndef PARAS_ZEPHYR_TASK_PRIO
#  ifdef CONFIG_PARAS_ZEPHYR_TASK_PRIO
#    define PARAS_ZEPHYR_TASK_PRIO CONFIG_PARAS_ZEPHYR_TASK_PRIO
#  else
#    define PARAS_ZEPHYR_TASK_PRIO ((PARAS_ZEPHYR_PRIO_HIGHEST + PARAS_ZEPHYR_PRIO_LOWEST) / 2)
#  endif
#endif

/* ---- Stacks ------------------------------------------------------------ */

/* Default task stack in bytes when the caller passes 0. */
#ifndef PARAS_ZEPHYR_TASK_STACK_BYTES
#  ifdef CONFIG_PARAS_ZEPHYR_TASK_STACK_SIZE
#    define PARAS_ZEPHYR_TASK_STACK_BYTES CONFIG_PARAS_ZEPHYR_TASK_STACK_SIZE
#  else
#    define PARAS_ZEPHYR_TASK_STACK_BYTES (16u * 1024u)
#  endif
#endif

/* Smallest stack any PARAS task gets, whatever the caller asks for. Zephyr's
 * TCP send runs part of the network stack on the calling thread, and the
 * C++ runtime (exceptions, vprintf in PVA_LOG) is not small; stack sizes
 * chosen for FreeRTOS+TCP (e.g. the 8 KiB monitor sender) are raised. */
#ifndef PARAS_ZEPHYR_TASK_MIN_STACK_BYTES
#  ifdef CONFIG_PARAS_ZEPHYR_TASK_MIN_STACK_SIZE
#    define PARAS_ZEPHYR_TASK_MIN_STACK_BYTES CONFIG_PARAS_ZEPHYR_TASK_MIN_STACK_SIZE
#  else
#    define PARAS_ZEPHYR_TASK_MIN_STACK_BYTES (12u * 1024u)
#  endif
#endif

/* Stack of the reaper thread that frees the stacks of ended tasks. */
#ifndef PARAS_ZEPHYR_REAPER_STACK_BYTES
#  define PARAS_ZEPHYR_REAPER_STACK_BYTES 2048
#endif

namespace pva {
namespace osal {
namespace zephyros {

/** @brief Milliseconds to a kernel timeout, rounded up to whole ticks. */
inline k_timeout_t msTimeout(unsigned int ms)
{
    return K_TICKS(k_ms_to_ticks_ceil64(ms));
}

/** @brief Clamp a value into the preemptible range an application may use. */
inline int clampPriority(int p)
{
    if(p < 0)
        return 0;
    if(p > K_LOWEST_APPLICATION_THREAD_PRIO)
        return K_LOWEST_APPLICATION_THREAD_PRIO;
    return p;
}

/**
 * @brief PARAS priority 0..99 (or kTaskPriorityDefault, < 0) to Zephyr.
 *
 * Linear, as on RTEMS; with fewer Zephyr levels than PARAS levels neighbouring
 * PARAS priorities share one (raise CONFIG_NUM_PREEMPT_PRIORITIES for more).
 */
inline int zephyrPriority(int priority)
{
    if(priority < 0)
        return clampPriority(PARAS_ZEPHYR_TASK_PRIO);
    const int p = priority > 99 ? 99 : priority;
    const int hi = PARAS_ZEPHYR_PRIO_HIGHEST;
    const int lo = PARAS_ZEPHYR_PRIO_LOWEST;
    return clampPriority(hi + ((99 - p) * (lo - hi)) / 99);
}

} // namespace zephyros
} // namespace osal
} // namespace pva

#endif /* OSAL_ZEPHYR_H_ */
