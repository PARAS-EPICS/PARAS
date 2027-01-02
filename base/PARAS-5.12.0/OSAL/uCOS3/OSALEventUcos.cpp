// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file OSALEventUcos.cpp
 * @brief OSAL event (signal and wait with timeout) on uC/OS-III. Implements
 *        OSALEvent.h.
 */
#include "OSALEvent.h"
#include "OSALAtomic.h"
#include "OSALConfig.h"

#if OSAL_IS_UCOS3

#include "OSALUcos.h"

namespace pva {
namespace osal {

/**
 * @brief Binary event on an OSSem, matching the FreeRTOS binary semaphore:
 *        signals while nothing waits collapse into one.
 *
 * Created on first use while the kernel runs. signalFromIsr() needs the event
 * to exist already (it has, if any task waited on it).
 */
class UcosEvent final : public IEvent
{
public:
    /**
     * @brief The semaphore is created at the first wait() (see OSALEvent.h).
     */
    UcosEvent() : created_(false) {}

    /** @brief Deletes the semaphore if it was created. */
    ~UcosEvent() override
    {
        if(created_)
        {
            OS_ERR err;
            OSSemDel(&sem_, OS_OPT_DEL_ALWAYS, &err);
        }
    }

    void signal() override
    {
        if(!ensureCreated())
            return;
        ucos::SchedLock lock;        /* check-and-post without a waiter racing */
        postIfClear();
    }

    void signalFromIsr() override
    {
        if(created_)
            postIfClear();           /* ISRs are not preempted by tasks */
    }

    void wait() override
    {
        if(!ensureCreated())
            return;
        OS_ERR err;
        OSSemPend(&sem_, 0u, OS_OPT_PEND_BLOCKING, 0, &err);
    }

private:
    /**
     * @brief Post the semaphore unless a signal is already pending (binary
     *        behaviour).
     */
    void postIfClear()
    {
        if(sem_.Ctr == 0u)
        {
            OS_ERR err;
            OSSemPost(&sem_, OS_OPT_POST_1, &err);
        }
    }

    /**
     * @brief Create the semaphore on first use, from a task once the kernel
     *        runs.
     *
     * @return false before OSStart() or inside an ISR
     */
    bool ensureCreated()
    {
        if(created_)
            return ucos::kernelRunning();
        if(!ucos::kernelRunning() || ucos::inIsr())
            return false;
        ucos::SchedLock lock;
        if(!created_)
        {
            OS_ERR err;
            OSSemCreate(&sem_, const_cast<CPU_CHAR*>("PARAS event"), 0u, &err);
            created_.store(err == OS_ERR_NONE);
        }
        return created_;
    }

    /**
     * @brief Read by signalFromIsr(): atomic, so an ISR sees it true only after
     *        OSSemCreate() has finished.
     */
    Atomic<bool> created_;
    OS_SEM sem_;
};

IEvent* createEvent()
{
    return new UcosEvent();
}

} // namespace osal
} // namespace pva

#endif /* OSAL_IS_UCOS3 */
