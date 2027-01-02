// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file OSALTaskZephyr.cpp
 * @brief OSAL task (thread with name, priority and stack size) on Zephyr.
 *        Implements OSALTask.h.
 */
#include "OSALTask.h"
#include "OSALConfig.h"

#if OSAL_IS_ZEPHYR

#include "OSALZephyr.h"

#include <new>

namespace pva {
namespace osal {

/*
 * Zephyr threads with stacks allocated at run time (k_thread_stack_alloc,
 * CONFIG_DYNAMIC_THREAD + CONFIG_DYNAMIC_THREAD_ALLOC).
 *
 * Each task gets a heap context that holds its k_thread object, its stack,
 * the function to run and, for a joinable task, the wrapper's "done"
 * semaphore. A thread cannot free the stack it is running on, so when the
 * function returns the task:
 *   1. destroys the function (everything it captured),
 *   2. gives the done semaphore (join() returns from here on),
 *   3. hands its context to the reaper thread and returns, which ends it.
 * The reaper waits until the thread has really ended (k_thread_join), then
 * frees the stack and the context. The task never touches the wrapper after
 * step 2, so the wrapper may be deleted as soon as join() returns.
 */

namespace {

/**
 * @brief A Zephyr thread with its stack, the function and the semaphore to give
 *        when it returns.
 *
 * Queued to the reaper when the thread ends.
 */
struct TaskContext
{
    void* fifoReserved;               /* first word: used by k_fifo */
    struct k_thread thread;
    k_thread_stack_t* stack;
    size_t stackBytes;
    std::function<void()> function;
    struct k_sem* done;               /* nullptr if detached */
};

/* ---- Reaper -------------------------------------------------------------- */

K_KERNEL_STACK_DEFINE(g_reaperStack, PARAS_ZEPHYR_REAPER_STACK_BYTES);
struct k_thread g_reaperThread;
struct k_fifo g_endedTasks;
atomic_t g_reaperState = ATOMIC_INIT(0);   /* 0 not started, 1 starting, 2 running */

/**
 * @brief The reaper thread: frees the stack and context of every ended task (a
 *        thread cannot free its own stack).
 */
void reaperEntry(void*, void*, void*)
{
    for(;;)
    {
        TaskContext* context =
            static_cast<TaskContext*>(k_fifo_get(&g_endedTasks, K_FOREVER));
        if(context == nullptr)
            continue;
        k_thread_join(&context->thread, K_FOREVER);
        k_thread_stack_free(context->stack);
        delete context;
    }
}

/**
 * @brief Started by the first createTask(); runs at the lowest PARAS priority,
 *        so freeing stacks never delays record processing.
 */
void ensureReaper()
{
    if(atomic_get(&g_reaperState) == 2)
        return;
    if(atomic_cas(&g_reaperState, 0, 1))
    {
        k_fifo_init(&g_endedTasks);
        k_tid_t tid = k_thread_create(&g_reaperThread, g_reaperStack,
                                      K_KERNEL_STACK_SIZEOF(g_reaperStack),
                                      reaperEntry, nullptr, nullptr, nullptr,
                                      zephyros::clampPriority(PARAS_ZEPHYR_PRIO_LOWEST),
                                      0, K_FOREVER);
#ifdef CONFIG_THREAD_NAME
        k_thread_name_set(tid, "paras_reaper");
#endif
        k_thread_start(tid);
        atomic_set(&g_reaperState, 2);
        return;
    }
    while(atomic_get(&g_reaperState) != 2)     /* another task is starting it */
        k_yield();
}

/**
 * @brief Entry point of every OSAL task on Zephyr: run the function, give the
 *        join semaphore, hand the context to the reaper.
 */
void taskEntry(void* p1, void*, void*)
{
    TaskContext* context = static_cast<TaskContext*>(p1);

    context->function();
    context->function = nullptr;               /* destroy captures before join() returns */

    if(context->done != nullptr)
        k_sem_give(context->done);

    k_fifo_put(&g_endedTasks, context);        /* reaper frees stack and context */
}

/** @brief ITask on a Zephyr thread with a heap-allocated stack. */
class ZephyrTask final : public ITask
{
public:
    ZephyrTask(const std::function<void()>& function,
               const char* name,
               unsigned int stackBytes,
               int priority = kTaskPriorityDefault)
        : function_(function),
          name_(name != nullptr ? name : "PVAT"),
          priority_(zephyros::zephyrPriority(priority)),
          stackBytes_(stackBytes == 0u ? PARAS_ZEPHYR_TASK_STACK_BYTES : stackBytes),
          started_(false)
    {
        if(stackBytes_ < PARAS_ZEPHYR_TASK_MIN_STACK_BYTES)
            stackBytes_ = PARAS_ZEPHYR_TASK_MIN_STACK_BYTES;
        k_sem_init(&done_, 0, 1);
    }

    /** @brief Joins the thread. */
    ~ZephyrTask() override
    {
        join();
    }

    bool start() override
    {
        if(started_)
            return false;
        k_sem_reset(&done_);
        if(!create(&done_))
            return false;
        started_ = true;
        return true;
    }

    bool startDetached() override
    {
        return create(nullptr);
    }

    void join() override
    {
        if(!started_)
            return;
        k_sem_take(&done_, K_FOREVER);
        started_ = false;
    }

private:
    /**
     * @brief Create and start the thread; `done` is the semaphore to give at
     *        the end (none for a detached task).
     *
     * @return false when memory or the thread could not be had
     */
    bool create(struct k_sem* done)
    {
        ensureReaper();

        TaskContext* context = new (std::nothrow) TaskContext();
        if(context == nullptr)
            return false;
        try
        {
            context->function = function_;
        }
        catch(...)
        {
            delete context;
            return false;
        }
        context->done = done;
        context->stackBytes = stackBytes_;
        context->stack = k_thread_stack_alloc(stackBytes_, 0);
        if(context->stack == nullptr)
        {
            delete context;
            return false;
        }

        uint32_t options = 0;
#ifdef CONFIG_FPU_SHARING
        options |= K_FP_REGS;                  /* records use floating point */
#endif

        /* Created suspended (K_FOREVER) so the name is set before it runs. */
        k_tid_t tid = k_thread_create(&context->thread, context->stack, stackBytes_,
                                      taskEntry, context, nullptr, nullptr,
                                      priority_, options, K_FOREVER);
        if(tid == nullptr)
        {
            k_thread_stack_free(context->stack);
            delete context;
            return false;
        }
#ifdef CONFIG_THREAD_NAME
        k_thread_name_set(tid, name_);
#endif
        k_thread_start(tid);
        return true;
    }

    std::function<void()> function_;
    const char* name_;              /* copied by k_thread_name_set() */
    int priority_;
    size_t stackBytes_;
    bool started_;
    struct k_sem done_;
};

} // namespace

ITask* createTask(const std::function<void()>& function)
{
    return new ZephyrTask(function, "PVAT", 0u);
}

ITask* createTask(const std::function<void()>& function,
                  const char* name,
                  unsigned int stackBytes)
{
    return new ZephyrTask(function, name, stackBytes);
}

ITask* createTask(const std::function<void()>& function,
                  const char* name,
                  unsigned int stackBytes,
                  int priority)
{
    return new ZephyrTask(function, name, stackBytes, priority);
}

int nativeTaskPriority(int priority)
{
    return zephyros::zephyrPriority(priority);
}

/**
 * @brief Free stack never used by the calling task, in bytes.
 *
 * Needs CONFIG_INIT_STACKS and CONFIG_THREAD_STACK_INFO (the stack is filled
 * with a pattern at creation); 0 without them.
 */
unsigned int currentTaskStackHighWaterBytes()
{
#if defined(CONFIG_INIT_STACKS) && defined(CONFIG_THREAD_STACK_INFO)
    size_t unused = 0;
    if(k_thread_stack_space_get(k_current_get(), &unused) == 0)
        return static_cast<unsigned int>(unused);
#endif
    return 0u;
}

void sleepMilliseconds(unsigned int milliseconds)
{
    if(milliseconds == 0u)
        k_yield();
    else
        k_sleep(zephyros::msTimeout(milliseconds));
}

} // namespace osal
} // namespace pva

#endif /* OSAL_IS_ZEPHYR */
