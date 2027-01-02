// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file OSALEventLinux.cpp
 * @brief Linux events (OSALEvent.h): a flag with a condition variable. signal()
 *        sets it and wakes the waiter; wait() blocks until it is set and clears
 *        it, so several signals before a wait count as one.
 *
 * There are no interrupts in a Linux process, so signalFromIsr() is signal().
 */
#include "OSALEvent.h"
#include "OSALConfig.h"

#if OSAL_IS_LINUX

#include <condition_variable>
#include <mutex>

namespace pva {
namespace osal {

/**
 * @brief IEvent on a std::mutex and std::condition_variable with a pending
 *        flag.
 */
class LinuxEvent final : public IEvent
{
public:
    /** @brief Not signalled. */
    LinuxEvent() : pending_(false) {}

    void signal() override
    {
        std::lock_guard<std::mutex> guard(mutex_);
        pending_ = true;
        condition_.notify_one();
    }

    void signalFromIsr() override
    {
        signal();
    }

    void wait() override
    {
        std::unique_lock<std::mutex> lock(mutex_);
        condition_.wait(lock, [this] { return pending_; });
        pending_ = false;
    }

private:
    std::mutex mutex_;
    std::condition_variable condition_;
    bool pending_;
};

IEvent* createEvent()
{
    return new LinuxEvent();
}

} // namespace osal
} // namespace pva

#endif /* OSAL_IS_LINUX */
