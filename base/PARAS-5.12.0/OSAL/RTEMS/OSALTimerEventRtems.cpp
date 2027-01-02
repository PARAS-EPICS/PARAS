// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file OSALTimerEventRtems.cpp
 * @brief OSAL periodic timer event on RTEMS. Implements OSALTimerEvent.h.
 */
#include "OSALTimerEvent.h"
#include "OSALConfig.h"

#if OSAL_IS_RTEMS

#include "OSALRtems.h"

namespace pva {
namespace osal {

/**
 * @brief Timer event without a separate timer task: wait() obtains a wake-up
 *        semaphore with a timeout that ends at the next deadline.
 *
 * A timeout means the period elapsed (returns true); a release means stop()
 * (returns false).
 *
 * Same behaviour as the FreeRTOS and uC/OS-III versions:
 *  - deadlines keep their phase from start(): start + n * period;
 *  - a late wait() returns at once, and missed periods collapse into one;
 *  - a one-shot timer fires once, then wait() blocks until stop();
 *  - stop() releases a waiting task, whose wait() returns false.
 * Resolution is one tick (CONFIGURE_MICROSECONDS_PER_TICK).
 *
 * The state is guarded by a mutex semaphore, so this is also correct on SMP.
 */
class RtemsTimerEvent final : public ITimerEvent
{
public:
    /**
     * @brief Not started; a mutex semaphore and a wake-up semaphore are
     *        created.
     */
    RtemsTimerEvent()
        : lock_(rtemsos::createMutexSemaphore("PTML")),
          wake_(rtemsos::createWakeSemaphore("PTMW")),
          running_(false), cancelled_(true), periodic_(false), fired_(false),
          period_(1u), next_(0u)
    {
    }

    /** @brief Stops the timer and deletes the semaphores. */
    ~RtemsTimerEvent() override
    {
        stop();
        rtemsos::deleteSemaphore(wake_);
        rtemsos::deleteSemaphore(lock_);
    }

    bool start(unsigned int periodMs, bool periodic) override
    {
        if(periodMs == 0u || !valid())
            return false;

        Guard guard(lock_);
        /* Drop a stale stop() wake-up. */
        while(rtems_semaphore_obtain(wake_, RTEMS_NO_WAIT, 0) == RTEMS_SUCCESSFUL)
        {
        }
        period_ = rtemsos::msToTicks(periodMs);
        next_ = rtems_clock_get_ticks_since_boot() + period_;
        periodic_ = periodic;
        fired_ = false;
        cancelled_ = false;
        running_ = true;
        return true;
    }

    void stop() override
    {
        if(!valid())
            return;
        {
            Guard guard(lock_);
            running_ = false;
            cancelled_ = true;
        }
        rtems_semaphore_release(wake_);          /* release a waiter */
    }

    bool wait() override
    {
        if(!valid())
            return false;

        for(;;)
        {
            rtems_interval remaining = 0u;
            {
                Guard guard(lock_);
                if(cancelled_ || !running_ || (!periodic_ && fired_))
                {
                    /* Stopped or one-shot spent: fall through to block
                     * until stop(). */
                    remaining = 0u;
                }
                else
                {
                    const rtems_interval now = rtems_clock_get_ticks_since_boot();
                    const int32_t left = static_cast<int32_t>(next_ - now);
                    if(left <= 0)
                    {
                        if(periodic_)
                        {
                            /* Next deadline after now, same phase. */
                            const rtems_interval late = static_cast<rtems_interval>(-left);
                            next_ += period_ * (late / period_ + 1u);
                        }
                        else
                        {
                            fired_ = true;
                        }
                        return true;
                    }
                    remaining = static_cast<rtems_interval>(left);
                }
            }

            if(remaining == 0u)
            {
                rtems_semaphore_obtain(wake_, RTEMS_WAIT, RTEMS_NO_TIMEOUT);
                return false;
            }

            const rtems_status_code sc =
                rtems_semaphore_obtain(wake_, RTEMS_WAIT, remaining);
            if(sc == RTEMS_SUCCESSFUL)
                return false;                    /* stop() */
            /* RTEMS_TIMEOUT: deadline reached, loop to fire. */
        }
    }

private:
    /** @brief Holds the RTEMS mutex semaphore `id` for its scope. */
    class Guard
    {
    public:
        /** @brief Obtain the semaphore (wait as long as needed). */
        explicit Guard(rtems_id id) : id_(id)
        {
            rtems_semaphore_obtain(id_, RTEMS_WAIT, RTEMS_NO_TIMEOUT);
        }
        /** @brief Release the semaphore. */
        ~Guard() { rtems_semaphore_release(id_); }
    private:
        rtems_id id_;
    };

    /** @brief True when both semaphores were created. */
    bool valid() const
    {
        return lock_ != RTEMS_ID_NONE && wake_ != RTEMS_ID_NONE;
    }

    rtems_id lock_;
    rtems_id wake_;
    bool running_;
    bool cancelled_;
    bool periodic_;
    bool fired_;
    rtems_interval period_;
    rtems_interval next_;
};

ITimerEvent* createTimerEvent()
{
    return new RtemsTimerEvent();
}

} // namespace osal
} // namespace pva

#endif /* OSAL_IS_RTEMS */
