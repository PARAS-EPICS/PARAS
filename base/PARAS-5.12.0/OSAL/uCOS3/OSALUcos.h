/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef OSAL_UCOS_H_
#define OSAL_UCOS_H_

/**
 * @file OSALUcos.h
 * @brief Internal helpers shared by the uC/OS-III OSAL files.
 *
 * Not part of the OSAL API; include only from the OSAL uC/OS-III source files.
 *
 * Rules every uC/OS-III OSAL file follows:
 *  - Wait only through the kernel (OSMutexPend, OSSemPend, OSTimeDly).
 *    A task that blocks in a host or C library call keeps the CPU from
 *    uC/OS-III's point of view, so lower-priority tasks stop running.
 *  - Kernel objects are created lazily, on first use while the kernel runs,
 *    so OSAL objects may be constructed before OSInit()/OSStart(). Before
 *    OSStart() there is only one thread, so lock/wait are no-ops then.
 */

extern "C" {
#include "os.h"
}

#include <stdint.h>

/* Priority of every PARAS task (uC/OS-III: 0 is highest). Must be below the
 * kernel's tick, statistics and timer tasks and above the idle task. PARAS
 * tasks share one priority and are time-sliced (round robin). */
#ifndef PARAS_UCOS_TASK_PRIO
#define PARAS_UCOS_TASK_PRIO 10u
#endif

/* The range PARAS priorities 99 .. 0 map onto (OSALTask.h); same rules:
 * below the kernel's own tasks, above idle, and below the TCP/IP stack's
 * task. Tasks at one priority are time-sliced. */
#ifndef PARAS_UCOS_PRIO_HIGHEST
#define PARAS_UCOS_PRIO_HIGHEST 5u
#endif
#ifndef PARAS_UCOS_PRIO_LOWEST
#define PARAS_UCOS_PRIO_LOWEST 30u
#endif

/* Default task stack in bytes when the caller passes 0. */
#ifndef PARAS_UCOS_TASK_STACK_BYTES
#define PARAS_UCOS_TASK_STACK_BYTES 16384u
#endif

namespace pva {
namespace osal {
namespace ucos {

/** @brief True once OSStart() is running the kernel. */
inline bool kernelRunning()
{
    return OSRunning == OS_STATE_OS_RUNNING;
}

/** @brief True inside an interrupt handler. */
inline bool inIsr()
{
    return OSIntNestingCtr > 0u;
}

/** @brief Milliseconds to ticks, rounded up; at least one tick for ms > 0. */
inline OS_TICK msToTicks(unsigned int ms)
{
    if(ms == 0u)
        return 0u;
    const uint64_t ticks =
        (static_cast<uint64_t>(ms) * OS_CFG_TICK_RATE_HZ + 999u) / 1000u;
    return ticks == 0u ? 1u : static_cast<OS_TICK>(ticks);
}

/** @brief Yield the CPU for at least one tick. */
inline void delayTicks(OS_TICK ticks)
{
    OS_ERR err;
    OSTimeDly(ticks == 0u ? 1u : ticks, OS_OPT_TIME_DLY, &err);
    (void)err;
}

/**
 * @brief Scheduler lock for short task-level critical sections (no-op before
 *        the kernel runs or inside an ISR).
 */
class SchedLock
{
public:
    /**
     * @brief Lock the scheduler (when the kernel runs and not in an ISR): no
     *        task switch until this object goes away.
     */
    SchedLock() : locked_(false)
    {
        if(kernelRunning() && !inIsr())
        {
            OS_ERR err;
            OSSchedLock(&err);
            locked_ = (err == OS_ERR_NONE);
        }
    }
    /** @brief Unlock the scheduler if it was locked. */
    ~SchedLock()
    {
        if(locked_)
        {
            OS_ERR err;
            OSSchedUnlock(&err);
        }
    }
private:
    bool locked_;
};

} // namespace ucos
} // namespace osal
} // namespace pva

#endif /* OSAL_UCOS_H_ */
