// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file OSALEventRtems.cpp
 * @brief OSAL event (signal and wait with timeout) on RTEMS. Implements
 *        OSALEvent.h.
 */
#include "OSALEvent.h"
#include "OSALConfig.h"

#if OSAL_IS_RTEMS

#include "OSALRtems.h"

namespace pva {
namespace osal {

/**
 * @brief Binary event on a Classic simple binary semaphore.
 *
 * Its count saturates at one, so signals while nothing waits collapse into one
 * pending wake-up (releasing an already-set semaphore just returns
 * RTEMS_UNSATISFIED). rtems_semaphore_release() on this kind of semaphore is
 * ISR-safe, so signalFromIsr() is the same call.
 */
class RtemsEvent final : public IEvent
{
public:
    /** @brief A binary semaphore ("PEVT"), not released yet. */
    RtemsEvent() : id_(rtemsos::createWakeSemaphore("PEVT")) {}

    /** @brief Deletes the semaphore. */
    ~RtemsEvent() override
    {
        rtemsos::deleteSemaphore(id_);
    }

    /** @brief True when the semaphore was created. */
    bool valid() const { return id_ != RTEMS_ID_NONE; }

    void signal() override
    {
        rtems_semaphore_release(id_);
    }

    void signalFromIsr() override
    {
        rtems_semaphore_release(id_);
    }

    void wait() override
    {
        rtems_semaphore_obtain(id_, RTEMS_WAIT, RTEMS_NO_TIMEOUT);
    }

private:
    rtems_id id_;
};

IEvent* createEvent()
{
    RtemsEvent* event = new RtemsEvent();
    if(!event->valid())
    {
        delete event;
        return nullptr;
    }
    return event;
}

} // namespace osal
} // namespace pva

#endif /* OSAL_IS_RTEMS */
