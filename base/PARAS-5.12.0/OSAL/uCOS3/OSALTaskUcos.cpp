// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file OSALTaskUcos.cpp
 * @brief OSAL task (thread with name, priority and stack size) on uC/OS-III.
 *        Implements OSALTask.h.
 */
#include "OSALTask.h"
#include "OSALConfig.h"

#if OSAL_IS_UCOS3

#include "OSALUcos.h"

#include <new>
#include <string>

namespace pva {
namespace osal {

/*
 * uC/OS-III tasks.
 *
 * OSTaskCreate() needs a caller-owned TCB and stack, so every OSAL task gets
 * a heap block holding both plus the function to run. The function returns
 * normally at the end: uC/OS-III then deletes the task (OS_TaskReturn on a
 * target; the POSIX port's thread wrapper in the simulator). A task never
 * calls OSTaskDel() on itself, because in the POSIX port the deleting thread
 * keeps running briefly after OSTaskDel() returns.
 *
 * The block cannot be freed by the task itself or right after join(): the
 * kernel still uses the TCB until the deletion finishes. Finished blocks go
 * on a list and are freed by a later createTask() once their TCB shows
 * OS_TASK_STATE_DEL on two successive passes, so the deleting thread has
 * certainly left the kernel.
 *
 * A task's priority comes from its PARAS priority (OSALTask.h), mapped onto
 * PARAS_UCOS_PRIO_HIGHEST .. PARAS_UCOS_PRIO_LOWEST; tasks created without
 * one run at PARAS_UCOS_TASK_PRIO. Tasks sharing a priority are time-sliced
 * (round robin, see ucosInit()).
 */

namespace {

/**
 * @brief A uC/OS-III task with its TCB, stack, function and the semaphore to
 *        post when it returns.
 */
struct TaskBlock
{
    OS_TCB tcb;
    CPU_STK* stack;
    CPU_STK_SIZE stackWords;
    std::function<void()> function;
    std::string name;
    OS_SEM* done;            /* posted when function returns; 0 if detached */
    bool finished;           /* function returned */
    int deletedPasses;       /* reaper passes that saw OS_TASK_STATE_DEL */
    TaskBlock* next;         /* reaper list */
};

TaskBlock* g_finished = 0;   /* protected by the scheduler lock */

/**
 * @brief Entry point of every OSAL task on uC/OS-III: run the function, post
 *        the join semaphore and queue the block to be freed by the next task
 *        creation.
 */
void taskEntry(void* argument)
{
    TaskBlock* block = static_cast<TaskBlock*>(argument);

    block->function();

    {
        ucos::SchedLock lock;
        block->finished = true;
        block->next = g_finished;
        g_finished = block;
        if(block->done != 0)
        {
            OS_ERR err;
            OSSemPost(block->done, OS_OPT_POST_1, &err);
        }
    }
    /* Return: the kernel deletes this task. */
}

/**
 * @brief Free the stacks of tasks that have ended, once uC/OS-III no longer
 *        uses them (after two passes).
 */
void reapFinishedTasks()
{
    TaskBlock* toFree = 0;
    {
        ucos::SchedLock lock;
        TaskBlock** link = &g_finished;
        while(*link != 0)
        {
            TaskBlock* block = *link;
            if(block->tcb.TaskState == (OS_STATE)OS_TASK_STATE_DEL &&
               ++block->deletedPasses >= 2)
            {
                *link = block->next;
                block->next = toFree;
                toFree = block;
            }
            else
            {
                link = &block->next;
            }
        }
    }
    while(toFree != 0)
    {
        TaskBlock* block = toFree;
        toFree = block->next;
        delete[] block->stack;
        delete block;
    }
}

/** @brief PARAS priority 0..99 to uC/OS-III (lower number runs first). */
OS_PRIO ucosPriority(int priority)
{
    if(priority < 0)
        return static_cast<OS_PRIO>(PARAS_UCOS_TASK_PRIO);
    const unsigned p = static_cast<unsigned>(priority > 99 ? 99 : priority);
    return static_cast<OS_PRIO>(
        PARAS_UCOS_PRIO_HIGHEST + ((99u - p) * (PARAS_UCOS_PRIO_LOWEST - PARAS_UCOS_PRIO_HIGHEST)) / 99u);
}

/** @brief ITask on a uC/OS-III task. */
class UcosTask final : public ITask
{
public:
    UcosTask(const std::function<void()>& function,
             const char* name,
             unsigned int stackBytes,
             int priority = kTaskPriorityDefault)
        : function_(function),
          priority_(ucosPriority(priority)),
          name_(name != 0 ? name : "PVATask"),
          stackBytes_(stackBytes == 0u ? PARAS_UCOS_TASK_STACK_BYTES : stackBytes),
          started_(false),
          doneCreated_(false)
    {
    }

    /** @brief Joins the task, then deletes its semaphore. */
    ~UcosTask() override
    {
        join();
        if(doneCreated_)
        {
            OS_ERR err;
            OSSemDel(&done_, OS_OPT_DEL_ALWAYS, &err);
        }
    }

    bool start() override
    {
        if(started_)
            return false;
        if(!doneCreated_)
        {
            OS_ERR err;
            OSSemCreate(&done_, const_cast<CPU_CHAR*>("PARAS task done"), 0u, &err);
            if(err != OS_ERR_NONE)
                return false;
            doneCreated_ = true;
        }
        if(!create(&done_))
            return false;
        started_ = true;
        return true;
    }

    bool startDetached() override
    {
        return create(0);
    }

    void join() override
    {
        if(!started_)
            return;
        OS_ERR err;
        OSSemPend(&done_, 0u, OS_OPT_PEND_BLOCKING, 0, &err);
        started_ = false;
    }

private:
    /**
     * @brief Create the task (after OSStart() only), freeing the blocks of
     *        tasks that have ended first.
     *
     * @return false before OSStart() or when memory or the kernel refused
     */
    bool create(OS_SEM* done)
    {
        if(!ucos::kernelRunning())
            return false;                     /* tasks start after OSStart() */

        reapFinishedTasks();

        CPU_STK_SIZE words = static_cast<CPU_STK_SIZE>(
            (stackBytes_ + sizeof(CPU_STK) - 1u) / sizeof(CPU_STK));
        if(words < OS_CFG_STK_SIZE_MIN)
            words = OS_CFG_STK_SIZE_MIN;

        TaskBlock* block = new (std::nothrow) TaskBlock();
        if(block == 0)
            return false;
        block->stack = new (std::nothrow) CPU_STK[words];
        if(block->stack == 0)
        {
            delete block;
            return false;
        }
        block->stackWords = words;
        block->function = function_;
        block->name = name_;
        block->done = done;
        block->finished = false;
        block->deletedPasses = 0;
        block->next = 0;

        OS_ERR err;
        OSTaskCreate(&block->tcb,
                     const_cast<CPU_CHAR*>(block->name.c_str()),
                     &taskEntry,
                     block,
                     priority_,
                     block->stack,
                     words / 10u,                 /* stack limit: 10 % left */
                     words,
                     0u,                          /* no task message queue */
                     0u,                          /* default time quanta */
                     0,
                     OS_OPT_TASK_STK_CHK | OS_OPT_TASK_STK_CLR,
                     &err);
        if(err != OS_ERR_NONE)
        {
            delete[] block->stack;
            delete block;
            return false;
        }
        return true;
    }

    std::function<void()> function_;
    OS_PRIO priority_;
    std::string name_;
    unsigned int stackBytes_;
    bool started_;
    bool doneCreated_;
    OS_SEM done_;
};

} // namespace

ITask* createTask(const std::function<void()>& function)
{
    return new UcosTask(function, "PVATask", 0u);
}

ITask* createTask(const std::function<void()>& function,
                  const char* name,
                  unsigned int stackBytes)
{
    return new UcosTask(function, name, stackBytes);
}

ITask* createTask(const std::function<void()>& function,
                  const char* name,
                  unsigned int stackBytes,
                  int priority)
{
    return new UcosTask(function, name, stackBytes, priority);
}

int nativeTaskPriority(int priority)
{
    return static_cast<int>(ucosPriority(priority));
}

unsigned int currentTaskStackHighWaterBytes()
{
#if (OS_CFG_STAT_TASK_STK_CHK_EN > 0u)
    CPU_STK_SIZE freeWords = 0u;
    CPU_STK_SIZE usedWords = 0u;
    OS_ERR err;
    OSTaskStkChk(0, &freeWords, &usedWords, &err);
    if(err == OS_ERR_NONE)
        return static_cast<unsigned int>(freeWords * sizeof(CPU_STK));
#endif
    return 0u;
}

void sleepMilliseconds(unsigned int milliseconds)
{
    if(!ucos::kernelRunning())
        return;
    ucos::delayTicks(ucos::msToTicks(milliseconds));   /* 0 ms: one tick */
}

} // namespace osal
} // namespace pva

#endif /* OSAL_IS_UCOS3 */
