// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file OSALTaskLinux.cpp
 * @brief Tasks (OSALTask.h): a named thread with a PARAS priority 0..99 (higher
 *        runs first) and a stack size, running a std::function.
 *
 * A joinable task can be waited for with join(), which is how modules stop
 * their workers. Linux: std::thread, named with pthread_setname_np (shown by
 * top -H). Tasks are time-shared unless real-time priorities are asked for
 * (PARAS_LINUX_RT_PRIORITIES): then SCHED_FIFO at the PARAS priority, which
 * needs CAP_SYS_NICE; if refused, a warning and tasks stay time-shared.
 */
#include "OSALTask.h"
#include <cerrno>
#include <time.h>
#include "OSALConfig.h"

#if OSAL_IS_LINUX

#include <thread>
#include <string>
#include <pthread.h>
#include <sched.h>
#include <cstring>
#include <cstdlib>
#include <cstdio>
#include <atomic>

namespace pva {
namespace osal {

/**
 * @brief ITask on std::thread, optionally SCHED_FIFO at the PARAS priority.
 */
class LinuxTask : public ITask
{
public:

    LinuxTask(const std::function<void()>& function, const char* name, int priority)
        : function_(function), name_(name != nullptr ? name : ""), priority_(priority)
    {
    }

    /** @brief Joins the thread. */
    ~LinuxTask() override
    {
        join();
    }

    bool start() override
    {
        try
        {
            thread_ = std::thread(named());
        }
        catch(...)
        {
            return false;
        }

        return true;
    }

    /**
     * @brief Detached workers are used for client connections: an idle client
     *        must not block acceptance of other TCP clients.
     *
     * The callable is copied into the std::thread before the temporary task
     * wrapper can be destroyed.
     */
    bool startDetached() override
    {
        try
        {
            std::thread worker(named());
            worker.detach();
        }
        catch(...)
        {
            return false;
        }

        return true;
    }

    void join() override
    {
        if(thread_.joinable())
            thread_.join();
    }

private:

    /**
     * @brief The task body, first naming the thread as the RTOS ports name
     *        their tasks, so `top -H`, `ps -L` and gdb show which task is
     *        which.
     *
     * Linux limits the name to 15 characters.
     */
    std::function<void()> named() const
    {
        const std::function<void()> function = function_;
        const std::string name = name_.substr(0, 15);
        const int priority = priority_;
        return [function, name, priority]()
        {
            if(!name.empty())
                ::pthread_setname_np(::pthread_self(), name.c_str());
            applyPriority(priority, name);
            function();
        };
    }

    /**
     * @brief SCHED_FIFO at the PARAS priority, only when asked for (see
     *        OSALTask.h); otherwise the thread stays time-shared.
     */
    static void applyPriority(int priority, const std::string& name)
    {
        if(priority < 0 || !realTimeRequested())
            return;
        sched_param param;
        param.sched_priority = priority < 1 ? 1 : (priority > 99 ? 99 : priority);
        const int rc = ::pthread_setschedparam(::pthread_self(), SCHED_FIFO, &param);
        static std::atomic<bool> warned(false);
        if(rc != 0 && !warned.exchange(true))
            std::fprintf(stderr, "PARAS: SCHED_FIFO refused for task %s (%s): tasks stay time-shared; "
                         "run as root, with CAP_SYS_NICE, or raise the rtprio limit\n",
                         name.c_str(), std::strerror(rc));
    }

    /**
     * @brief True when PARAS_LINUX_RT_PRIORITIES=1 asks for real-time
     *        priorities.
     */
    static bool realTimeRequested()
    {
        const char* v = std::getenv("PARAS_LINUX_RT_PRIORITIES");
        return v != nullptr && std::strcmp(v, "1") == 0;
    }

    std::function<void()> function_;
    std::string name_;
    int priority_;
    std::thread thread_;
};


ITask* createTask(const std::function<void()>& function)
{
    return new LinuxTask(function, nullptr, kTaskPriorityDefault);
}

ITask* createTask(const std::function<void()>& function,
                  const char* name,
                  unsigned int /*stackBytes*/)
{
    return new LinuxTask(function, name, kTaskPriorityDefault);
}

ITask* createTask(const std::function<void()>& function,
                  const char* name,
                  unsigned int /*stackBytes*/,
                  int priority)
{
    return new LinuxTask(function, name, priority);
}

int nativeTaskPriority(int priority)
{
    return priority;
}

void sleepMilliseconds(unsigned int milliseconds)
{
    struct timespec request;
    request.tv_sec = static_cast<time_t>(milliseconds / 1000u);
    request.tv_nsec = static_cast<long>(milliseconds % 1000u) * 1000000L;
    while(::nanosleep(&request, &request) != 0 && errno == EINTR) {}
}

unsigned int currentTaskStackHighWaterBytes()
{
    return 0;  // not tracked for std::thread stacks
}

} // namespace osal
} // namespace pva

#endif
