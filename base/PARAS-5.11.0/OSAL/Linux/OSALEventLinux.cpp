// SPDX-License-Identifier: LicenseRef-PARAS
#include "OSALEvent.h"
#include "OSALConfig.h"

#if OSAL_IS_LINUX

#include <condition_variable>
#include <mutex>

namespace pva {
namespace osal {

class LinuxEvent final : public IEvent
{
public:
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
