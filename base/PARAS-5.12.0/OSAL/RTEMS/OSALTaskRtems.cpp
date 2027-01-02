// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file OSALTaskRtems.cpp
 * @brief OSAL task (thread with name, priority and stack size) on RTEMS.
 *        Implements OSALTask.h.
 */
#include "OSALTask.h"
#include "OSALConfig.h"

#if OSAL_IS_RTEMS

#include "OSALRtems.h"

#include <new>

namespace pva {
namespace osal {

/*
 * RTEMS Classic API tasks.
 *
 * Each task gets a heap context holding the function to run and, for a
 * joinable task, the id of the wrapper's "done" semaphore. The task frees
 * the context, releases the semaphore and ends with rtems_task_exit(); RTEMS
 * then reclaims the TCB and stack itself, so no reaper is needed.
 *
 * The context is freed before the release, so everything the function
 * captured is destroyed by the time join() returns, and the task never
 * touches the wrapper after the release.
 */

namespace {

/**
 * @brief What a new RTEMS task gets: the function to run and the semaphore to
 *        release when it returns.
 */
struct TaskContext
{
    std::function<void()> function;
    rtems_id done;                       /* RTEMS_ID_NONE if detached */
};

/**
 * @brief Entry point of every OSAL task on RTEMS: run the function, free the
 *        context, release the join semaphore, end the task (rtems_task_exit).
 */
rtems_task taskEntry(rtems_task_argument argument)
{
    TaskContext* context = reinterpret_cast<TaskContext*>(argument);

    context->function();

    const rtems_id done = context->done;
    delete context;
    if(done != RTEMS_ID_NONE)
        rtems_semaphore_release(done);

    rtems_task_exit();
}

/** @brief PARAS priority 0..99 to RTEMS (lower number runs first). */
rtems_task_priority rtemsPriority(int priority)
{
    if(priority < 0)
        return static_cast<rtems_task_priority>(PARAS_RTEMS_TASK_PRIO);
    const unsigned p = static_cast<unsigned>(priority > 99 ? 99 : priority);
    return static_cast<rtems_task_priority>(
        PARAS_RTEMS_PRIO_HIGHEST + ((99u - p) * (PARAS_RTEMS_PRIO_LOWEST - PARAS_RTEMS_PRIO_HIGHEST)) / 99u);
}

/**
 * @brief ITask on an RTEMS task; a semaphore released when the function returns
 *        makes join() possible.
 */
class RtemsTask final : public ITask
{
public:
    RtemsTask(const std::function<void()>& function,
              const char* name,
              unsigned int stackBytes,
              int priority = kTaskPriorityDefault)
        : function_(function),
          priority_(rtemsPriority(priority)),
          name_(rtemsos::makeName(name != 0 ? name : "PVAT")),
          stackBytes_(stackBytes == 0u ? PARAS_RTEMS_TASK_STACK_BYTES : stackBytes),
          started_(false),
          done_(RTEMS_ID_NONE)
    {
        if(stackBytes_ < PARAS_RTEMS_TASK_MIN_STACK_BYTES)
            stackBytes_ = PARAS_RTEMS_TASK_MIN_STACK_BYTES;
        if(stackBytes_ < RTEMS_MINIMUM_STACK_SIZE)
            stackBytes_ = RTEMS_MINIMUM_STACK_SIZE;
    }

    /** @brief Joins the task, then deletes the semaphore. */
    ~RtemsTask() override
    {
        join();
        rtemsos::deleteSemaphore(done_);
    }

    bool start() override
    {
        if(started_)
            return false;
        if(done_ == RTEMS_ID_NONE)
        {
            if(rtems_semaphore_create(rtems_build_name('P', 'J', 'O', 'N'), 0,
                                      RTEMS_COUNTING_SEMAPHORE | RTEMS_PRIORITY | RTEMS_LOCAL,
                                      0, &done_) != RTEMS_SUCCESSFUL)
            {
                done_ = RTEMS_ID_NONE;
                return false;
            }
        }
        if(!create(done_))
            return false;
        started_ = true;
        return true;
    }

    bool startDetached() override
    {
        return create(RTEMS_ID_NONE);
    }

    void join() override
    {
        if(!started_)
            return;
        rtems_semaphore_obtain(done_, RTEMS_WAIT, RTEMS_NO_TIMEOUT);
        started_ = false;
    }

private:
    /**
     * @brief Create and start the RTEMS task; `done` is the semaphore to
     *        release at the end (none for a detached task).
     *
     * @return false if RTEMS refused
     */
    bool create(rtems_id done)
    {
        TaskContext* context = 0;
        try
        {
            context = new TaskContext();
            context->function = function_;
            context->done = done;
        }
        catch(...)
        {
            delete context;
            return false;
        }

        rtems_id id = RTEMS_ID_NONE;
        rtems_status_code sc = rtems_task_create(
            name_,
            priority_,
            stackBytes_,
            RTEMS_PREEMPT | RTEMS_TIMESLICE | RTEMS_ASR | RTEMS_INTERRUPT_LEVEL(0),
            RTEMS_FLOATING_POINT | RTEMS_LOCAL,
            &id);
        if(sc != RTEMS_SUCCESSFUL)
        {
            delete context;
            return false;
        }

        sc = rtems_task_start(id, &taskEntry,
                              reinterpret_cast<rtems_task_argument>(context));
        if(sc != RTEMS_SUCCESSFUL)
        {
            rtems_task_delete(id);
            delete context;
            return false;
        }
        return true;
    }

    std::function<void()> function_;
    rtems_task_priority priority_;
    rtems_name name_;
    size_t stackBytes_;
    bool started_;
    rtems_id done_;
};

} // namespace

ITask* createTask(const std::function<void()>& function)
{
    return new RtemsTask(function, "PVAT", 0u);
}

ITask* createTask(const std::function<void()>& function,
                  const char* name,
                  unsigned int stackBytes)
{
    return new RtemsTask(function, name, stackBytes);
}

ITask* createTask(const std::function<void()>& function,
                  const char* name,
                  unsigned int stackBytes,
                  int priority)
{
    return new RtemsTask(function, name, stackBytes, priority);
}

int nativeTaskPriority(int priority)
{
    return static_cast<int>(rtemsPriority(priority));
}

/**
 * @brief RTEMS has no per-task "minimum free stack" call in the Classic API.
 *
 * Build with CONFIGURE_STACK_CHECKER_ENABLED and use
 * rtems_stack_checker_report_usage() to size stacks instead.
 */
unsigned int currentTaskStackHighWaterBytes()
{
    return 0u;
}

void sleepMilliseconds(unsigned int milliseconds)
{
    if(milliseconds == 0u)
        rtems_task_wake_after(RTEMS_YIELD_PROCESSOR);
    else
        rtems_task_wake_after(rtemsos::msToTicks(milliseconds));
}

} // namespace osal
} // namespace pva

#endif /* OSAL_IS_RTEMS */
