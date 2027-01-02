// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file OSALTimerEventUcos.cpp
 * @brief OSAL periodic timer event on uC/OS-III. Implements OSALTimerEvent.h.
 */
#include "OSALTimerEvent.h"
#include "OSALConfig.h"

#if OSAL_IS_UCOS3

#include "OSALUcos.h"

namespace pva {
namespace osal {

/**
 * @brief Timer event for uC/OS-III without a separate timer task: wait() pends
 *        on a semaphore with a timeout that ends at the next deadline.
 *
 * A timeout means the period elapsed (returns true); a post means stop()
 * (returns false).
 *
 * Same behaviour as the FreeRTOS version:
 *  - deadlines keep their phase from start(): start + n * period;
 *  - a late wait() returns at once, and missed periods collapse into one;
 *  - a one-shot timer fires once, then wait() blocks until stop();
 *  - stop() releases a waiting task, whose wait() returns false.
 * Resolution is one tick (OS_CFG_TICK_RATE_HZ).
 */
class UcosTimerEvent final : public ITimerEvent
{
public:
    /** @brief Not started; the semaphore is created on first use. */
    UcosTimerEvent()
        : created_(false), running_(false), cancelled_(true),
          periodic_(false), fired_(false), period_(1u), next_(0u)
    {
    }

    /** @brief Stops the timer and deletes the semaphore if it was created. */
    ~UcosTimerEvent() override
    {
        stop();
        if(created_)
        {
            OS_ERR err;
            OSSemDel(&sem_, OS_OPT_DEL_ALWAYS, &err);
        }
    }

    bool start(unsigned int periodMs, bool periodic) override
    {
        if(periodMs == 0u || !ensureCreated())
            return false;
        OS_ERR err;
        ucos::SchedLock lock;
        OSSemSet(&sem_, 0u, &err);              /* drop a stale stop() */
        period_ = ucos::msToTicks(periodMs);
        next_ = OSTimeGet(&err) + period_;
        periodic_ = periodic;
        fired_ = false;
        cancelled_ = false;
        running_ = true;
        return true;
    }

    void stop() override
    {
        running_ = false;
        cancelled_ = true;
        if(!created_ || !ucos::kernelRunning())
            return;
        ucos::SchedLock lock;
        if(sem_.Ctr == 0u)
        {
            OS_ERR err;
            OSSemPost(&sem_, OS_OPT_POST_1, &err);   /* release a waiter */
        }
    }

    bool wait() override
    {
        if(!ensureCreated())
            return false;
        for(;;)
        {
            OS_ERR err;
            if(cancelled_ || !running_ || (!periodic_ && fired_))
            {
                /* Stopped or one-shot spent: block until stop(). */
                OSSemPend(&sem_, 0u, OS_OPT_PEND_BLOCKING, 0, &err);
                return false;
            }

            const OS_TICK now = OSTimeGet(&err);
            const int32_t remaining = static_cast<int32_t>(next_ - now);
            if(remaining <= 0)
            {
                if(periodic_)
                {
                    /* Next deadline after now, same phase. */
                    const OS_TICK late = static_cast<OS_TICK>(-remaining);
                    next_ += period_ * (late / period_ + 1u);
                }
                else
                {
                    fired_ = true;
                }
                return true;
            }

            OSSemPend(&sem_, static_cast<OS_TICK>(remaining),
                      OS_OPT_PEND_BLOCKING, 0, &err);
            if(err == OS_ERR_NONE)
                return false;                   /* stop() */
            /* OS_ERR_TIMEOUT: deadline reached, loop to fire. */
        }
    }

private:
    /**
     * @brief Create the semaphore on first use, from a task once the kernel
     *        runs.
     *
     * @return false before OSStart() or inside an ISR
     */
    bool ensureCreated()
    {
        if(created_)
            return ucos::kernelRunning();
        if(!ucos::kernelRunning() || ucos::inIsr())
            return false;
        ucos::SchedLock lock;
        if(!created_)
        {
            OS_ERR err;
            OSSemCreate(&sem_, const_cast<CPU_CHAR*>("PARAS timer"), 0u, &err);
            created_ = (err == OS_ERR_NONE);
        }
        return created_;
    }

    volatile bool created_;
    volatile bool running_;
    volatile bool cancelled_;
    bool periodic_;
    bool fired_;
    OS_TICK period_;
    OS_TICK next_;
    OS_SEM sem_;
};

ITimerEvent* createTimerEvent()
{
    return new UcosTimerEvent();
}

} // namespace osal
} // namespace pva

#endif /* OSAL_IS_UCOS3 */
