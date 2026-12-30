// SPDX-License-Identifier: LicenseRef-PARAS
#include "OSALTimerEvent.h"
#include "OSALConfig.h"

#if OSAL_IS_LINUX

#include <chrono>
#include <condition_variable>
#include <mutex>

namespace pva {
namespace osal {

class LinuxTimerEvent : public ITimerEvent
{
public:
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
