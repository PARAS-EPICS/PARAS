// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file OSALTimerEventLinux.cpp
 * @brief Periodic and one-shot timers (OSALTimerEvent.h): start(periodMs,
 *        periodic), then a task loops on wait(), which returns at each expiry.
 *
 * This is what drives the periodic scan rates (.1 second ... 10 second). An
 * expiry missed while the task was busy is not queued: the next wait() returns
 * once, not once per missed period, so a slow scan does not run several times
 * in a burst. Linux: a deadline and a condition variable; the deadline advances
 * by whole periods, so the rate does not drift.
 */
#include "OSALTimerEvent.h"
#include "OSALConfig.h"

#if OSAL_IS_LINUX

#include <chrono>
#include <condition_variable>
#include <mutex>

namespace pva {
namespace osal {

/**
 * @brief ITimerEvent on std::condition_variable waits against the steady clock.
 */
class LinuxTimerEvent : public ITimerEvent
{
public:
    /** @brief Not started. */
    LinuxTimerEvent()
        : running_(false), periodic_(false), periodMs_(0), generation_(0)
    {
    }

    bool start(unsigned int periodMs, bool periodic) override
    {
        if(periodMs == 0)
            return false;

        std::lock_guard<std::mutex> guard(mutex_);
        periodMs_ = periodMs;
        periodic_ = periodic;
        running_ = true;
        ++generation_;
        deadline_ = Clock::now() + std::chrono::milliseconds(periodMs_);
        condition_.notify_all();
        return true;
    }

    void stop() override
    {
        std::lock_guard<std::mutex> guard(mutex_);
        running_ = false;
        ++generation_;
        condition_.notify_all();
    }

    bool wait() override
    {
        std::unique_lock<std::mutex> lock(mutex_);
        const unsigned long myGeneration = generation_;

        while(running_ && generation_ == myGeneration)
        {
            if(condition_.wait_until(lock, deadline_) == std::cv_status::timeout)
            {
                if(!running_ || generation_ != myGeneration)
                    break;

                if(!periodic_)
                {
                    running_ = false;
                }
                else
                {
                    const Clock::time_point now = Clock::now();
                    do
                    {
                        deadline_ += std::chrono::milliseconds(periodMs_);
                    }
                    while(deadline_ <= now);
                }
                return true;
            }
        }
        return false;
    }

private:
    typedef std::chrono::steady_clock Clock;
    std::mutex mutex_;
    std::condition_variable condition_;
    bool running_;
    bool periodic_;
    unsigned int periodMs_;
    unsigned long generation_;
    Clock::time_point deadline_;
};

ITimerEvent* createTimerEvent()
{
    return new LinuxTimerEvent();
}

} // namespace osal
} // namespace pva

#endif /* OSAL_IS_LINUX */
