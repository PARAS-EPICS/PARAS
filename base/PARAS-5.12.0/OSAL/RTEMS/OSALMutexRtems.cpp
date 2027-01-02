// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file OSALMutexRtems.cpp
 * @brief OSAL mutex on RTEMS, with priority inheritance. Implements
 *        OSALMutex.h.
 */
#include "OSALMutex.h"
#include "OSALConfig.h"

#if OSAL_IS_RTEMS

#include "OSALRtems.h"

namespace pva {
namespace osal {

/**
 * @brief Classic API binary semaphore: priority inheritance, and the owner may
 *        obtain it again (nesting), so the same class serves createMutex() and
 *        createRecursiveMutex(), as on uC/OS-III.
 *
 * RTEMS objects can be created as soon as global constructors run (in the
 * initialization task), so the semaphore is created eagerly.
 */
class RtemsMutex final : public IMutex
{
public:
    /** @brief A binary semaphore with priority inheritance ("PMTX"). */
    RtemsMutex() : id_(rtemsos::createMutexSemaphore("PMTX")) {}

    /** @brief Deletes the semaphore. */
    ~RtemsMutex() override
    {
        rtemsos::deleteSemaphore(id_);
    }

    void lock() override
    {
        if(id_ != RTEMS_ID_NONE)
            rtems_semaphore_obtain(id_, RTEMS_WAIT, RTEMS_NO_TIMEOUT);
    }

    void unlock() override
    {
        if(id_ != RTEMS_ID_NONE)
            rtems_semaphore_release(id_);
    }

    bool tryLock() override
    {
        return id_ != RTEMS_ID_NONE &&
               rtems_semaphore_obtain(id_, RTEMS_NO_WAIT, 0) == RTEMS_SUCCESSFUL;
    }

private:
    rtems_id id_;
};

IMutex* createMutex()
{
    return new RtemsMutex();
}

IMutex* createRecursiveMutex()
{
    return new RtemsMutex();
}

} // namespace osal
} // namespace pva

#endif /* OSAL_IS_RTEMS */
