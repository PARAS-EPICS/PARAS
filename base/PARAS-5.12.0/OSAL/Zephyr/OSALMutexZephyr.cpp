// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file OSALMutexZephyr.cpp
 * @brief OSAL mutex on Zephyr (k_mutex, which has priority inheritance).
 *        Implements OSALMutex.h.
 */
#include "OSALMutex.h"
#include "OSALConfig.h"

#if OSAL_IS_ZEPHYR

#include "OSALZephyr.h"

namespace pva {
namespace osal {

/**
 * @brief k_mutex: priority inheritance, and the owner may lock it again (it
 *        counts nested locks), so the same class serves createMutex() and
 *        createRecursiveMutex(), as on RTEMS and uC/OS-III. k_mutex_init()
 *        needs no kernel object allocation and is valid as soon as global
 *        constructors run, so g_logMutex works from the first log line.
 *
 * Task context only (a k_mutex is never taken in an ISR; see OSALEvent.h).
 */
class ZephyrMutex final : public IMutex
{
public:
    /** @brief Initialises the k_mutex. */
    ZephyrMutex()
    {
        k_mutex_init(&mutex_);
    }

    void lock() override
    {
        k_mutex_lock(&mutex_, K_FOREVER);
    }

    void unlock() override
    {
        k_mutex_unlock(&mutex_);
    }

    bool tryLock() override
    {
        return k_mutex_lock(&mutex_, K_NO_WAIT) == 0;
    }

private:
    struct k_mutex mutex_;
};

IMutex* createMutex()
{
    return new ZephyrMutex();
}

IMutex* createRecursiveMutex()
{
    return new ZephyrMutex();
}

} // namespace osal
} // namespace pva

#endif /* OSAL_IS_ZEPHYR */
