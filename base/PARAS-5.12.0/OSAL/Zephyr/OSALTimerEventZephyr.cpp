// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file OSALTimerEventZephyr.cpp
 * @brief OSAL periodic timer event on Zephyr. Implements OSALTimerEvent.h.
 */
#include "OSALTimerEvent.h"
#include "OSALConfig.h"

#if OSAL_IS_ZEPHYR

#include "OSALZephyr.h"

namespace pva {
namespace osal {

/**
 * @brief Timer event without a k_timer: wait() takes a wake-up semaphore with a
 *        timeout that ends at the next deadline.
 *
 * A timeout means the period elapsed (returns true); a give means stop()
 * (returns false).
 *
 * Same behaviour as the FreeRTOS, uC/OS-III and RTEMS versions:
 *  - deadlines keep their phase from start(): start + n * period;
 *  - a late wait() returns at once, and missed periods collapse into one;
 *  - a one-shot timer fires once, then wait() blocks until stop();
 *  - stop() releases a waiting task, whose wait() returns false.
 * Resolution is one tick (CONFIG_SYS_CLOCK_TICKS_PER_SEC). Deadlines are
 * kept in 64-bit ticks (k_uptime_ticks), so they never wrap.
 *
 * The state is guarded by a k_mutex, so this is also correct on SMP.
 */
class ZephyrTimerEvent final : public ITimerEvent
{
public:
    /** @brief Not started; initialises the mutex and the wake-up semaphore. */
    ZephyrTimerEvent()
        : running_(false), cancelled_(true), periodic_(false), fired_(false),
          period_(1), next_(0)
    {
        k_mutex_init(&lock_);
        k_sem_init(&wake_, 0, 1);
    }

    /** @brief Stops the timer. */
    ~ZephyrTimerEvent() override
    {
        stop();
    }

    bool start(unsigned int periodMs, bool periodic) override
    {
        if(periodMs == 0u)
            return false;

        Guard guard(lock_);
        k_sem_reset(&wake_);                     /* drop a stale stop() wake-up */
        period_ = static_cast<int64_t>(k_ms_to_ticks_ceil64(periodMs));
        if(period_ < 1)
            period_ = 1;
        next_ = k_uptime_ticks() + period_;
        periodic_ = periodic;
        fired_ = false;
        cancelled_ = false;
        running_ = true;
        return true;
    }

    void stop() override
    {
        {
            Guard guard(lock_);
            running_ = false;
            cancelled_ = true;
        }
        k_sem_give(&wake_);                      /* release a waiter */
    }

    bool wait() override
    {
        for(;;)
        {
            int64_t remaining = 0;
            {
                Guard guard(lock_);
                if(cancelled_ || !running_ || (!periodic_ && fired_))
                {
                    /* Stopped or one-shot spent: block until stop(). */
                    remaining = 0;
                }
                else
                {
                    const int64_t left = next_ - k_uptime_ticks();
                    if(left <= 0)
                    {
                        if(periodic_)
                        {
                            /* Next deadline after now, same phase. */
                            next_ += period_ * ((-left) / period_ + 1);
                        }
                        else
                        {
                            fired_ = true;
                        }
                        return true;
                    }
                    remaining = left;
                }
            }

            if(remaining == 0)
            {
                k_sem_take(&wake_, K_FOREVER);
                return false;
            }

            if(k_sem_take(&wake_, K_TICKS(remaining)) == 0)
                return false;                    /* stop() */
            /* -EAGAIN: deadline reached, loop to fire. */
        }
    }

private:
    /** @brief Holds a k_mutex for its scope. */
    class Guard
    {
    public:
        /** @brief Lock `m` (waiting as long as needed). */
        explicit Guard(struct k_mutex& m) : m_(m) { k_mutex_lock(&m_, K_FOREVER); }
        /** @brief Unlock the mutex. */
        ~Guard() { k_mutex_unlock(&m_); }
    private:
        struct k_mutex& m_;
    };

    struct k_mutex lock_;
    struct k_sem wake_;
    bool running_;
    bool cancelled_;
    bool periodic_;
    bool fired_;
    int64_t period_;                             /* ticks */
    int64_t next_;                               /* tick of the next deadline */
};

ITimerEvent* createTimerEvent()
{
    return new ZephyrTimerEvent();
}

} // namespace osal
} // namespace pva

#endif /* OSAL_IS_ZEPHYR */
