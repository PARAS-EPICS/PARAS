// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file OSALEventZephyr.cpp
 * @brief OSAL event (signal and wait with timeout) on Zephyr. Implements
 *        OSALEvent.h.
 */
#include "OSALEvent.h"
#include "OSALConfig.h"

#if OSAL_IS_ZEPHYR

#include "OSALZephyr.h"

#include <new>

namespace pva {
namespace osal {

/**
 * @brief Binary event on a k_sem with limit 1: giving an already-given
 *        semaphore leaves its count at 1, so signals while nothing waits
 *        collapse into one pending wake-up. k_sem_give() is ISR-safe (it never
 *        blocks), so signalFromIsr() is the same call, and no signal is ever
 *        lost: the semaphore exists from construction.
 */
class ZephyrEvent final : public IEvent
{
public:
    /** @brief A semaphore with limit 1, not given. */
    ZephyrEvent()
    {
        k_sem_init(&sem_, 0, 1);
    }

    void signal() override
    {
        k_sem_give(&sem_);
    }

    void signalFromIsr() override
    {
        k_sem_give(&sem_);
    }

    void wait() override
    {
        k_sem_take(&sem_, K_FOREVER);
    }

private:
    struct k_sem sem_;
};

IEvent* createEvent()
{
    return new (std::nothrow) ZephyrEvent();
}

} // namespace osal
} // namespace pva

#endif /* OSAL_IS_ZEPHYR */
