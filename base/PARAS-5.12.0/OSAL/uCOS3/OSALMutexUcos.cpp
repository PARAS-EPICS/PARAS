// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file OSALMutexUcos.cpp
 * @brief OSAL mutex on uC/OS-III (OS_MUTEX, which has priority inheritance).
 *        Implements OSALMutex.h.
 */
#include "OSALMutex.h"
#include "OSALConfig.h"

#if OSAL_IS_UCOS3

#include "OSALUcos.h"

namespace pva {
namespace osal {

/**
 * @brief uC/OS-III mutex (OSMutex): priority inheritance, and an owner may lock
 *        it again (OwnerNestingCtr), so the same class serves createMutex() and
 *        createRecursiveMutex().
 *
 * Created on first use while the kernel runs, so a mutex may be constructed
 * before OSStart(); before that, lock()/unlock() do nothing (one thread only).
 */
class UcosMutex final : public IMutex
{
public:
    /** @brief The OS_MUTEX is created on first use. */
    UcosMutex() : created_(false) {}

    /** @brief Deletes the mutex if it was created. */
    ~UcosMutex() override
    {
        if(created_)
        {
            OS_ERR err;
            OSMutexDel(&mutex_, OS_OPT_DEL_ALWAYS, &err);
        }
    }

    void lock() override
    {
        if(!ensureCreated())
            return;
        OS_ERR err;
        OSMutexPend(&mutex_, 0u, OS_OPT_PEND_BLOCKING, 0, &err);
    }

    void unlock() override
    {
        if(!created_ || !ucos::kernelRunning())
            return;
        OS_ERR err;
        OSMutexPost(&mutex_, OS_OPT_POST_NONE, &err);
    }

    bool tryLock() override
    {
        if(!ucos::kernelRunning() && !ucos::inIsr())
            return true;                 /* as lock(): before the kernel runs there is one task */
        if(!ensureCreated())
            return false;
        OS_ERR err;
        OSMutexPend(&mutex_, 0u, OS_OPT_PEND_NON_BLOCKING, 0, &err);
        /* OS_ERR_MUTEX_OWNER: already ours, and uC/OS-III counted one more
         * nesting level, as lock() does here; the caller's unlock() undoes it. */
        return err == OS_ERR_NONE || err == OS_ERR_MUTEX_OWNER;
    }

private:
    /**
     * @brief Create the mutex on first use, from a task once the kernel runs.
     *
     * @return false before OSStart() or inside an ISR
     */
    bool ensureCreated()
    {
        if(created_)
            return ucos::kernelRunning();
        if(!ucos::kernelRunning() || ucos::inIsr())
            return false;
        ucos::SchedLock lock;        /* two tasks may race to create it */
        if(!created_)
        {
            OS_ERR err;
            OSMutexCreate(&mutex_, const_cast<CPU_CHAR*>("PARAS mutex"), &err);
            created_ = (err == OS_ERR_NONE);
        }
        return created_;
    }

    bool created_;
    OS_MUTEX mutex_;
};

IMutex* createMutex()
{
    return new UcosMutex();
}

IMutex* createRecursiveMutex()
{
    return new UcosMutex();
}

} // namespace osal
} // namespace pva

#endif /* OSAL_IS_UCOS3 */
