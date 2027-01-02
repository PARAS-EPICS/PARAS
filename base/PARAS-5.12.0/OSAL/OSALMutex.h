/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file OSALMutex.h
 * @brief OSAL mutex: a mutual exclusion lock with one API on every OS.
 */
#ifndef OSAL_MUTEX_H_
#define OSAL_MUTEX_H_

namespace pva {
namespace osal {

/**
 * @brief A mutex (mutual exclusion lock): while one task holds it, any other
 *        task calling lock() waits.
 *
 * Use one to protect data shared between tasks, and hold it only for the few
 * lines that touch that data. On the RTOS ports (FreeRTOS, uC/OS-III, RTEMS,
 * Zephyr) the mutex has priority inheritance: a low-priority task holding it is
 * raised while a higher-priority task waits for it. The Linux port is a plain
 * std::mutex.
 */
class IMutex
{
public:
    virtual ~IMutex() = default;

    virtual void lock() = 0;
    virtual void unlock() = 0;
    /**
     * @brief Take the mutex only if it is free now; true when taken (then
     *        unlock() it).
     *
     * Never blocks. Used for bounded waits, e.g. port ownership.
     */
    virtual bool tryLock() = 0;
};


/**
 * @brief Locks in its constructor and unlocks in its destructor (RAII): the mutex
 * is released however the scope is left (return, break, exception), so it
 * cannot be forgotten.
 *     { pva::osal::LockGuard g(*mutex_); shared_ = value; }   // unlocked here
 */
class LockGuard
{
public:
    explicit LockGuard(IMutex& mutex)
        : mutex_(mutex)
    {
        mutex_.lock();
    }

    ~LockGuard()
    {
        mutex_.unlock();
    }

private:
    IMutex& mutex_;
};


/**
 * @brief createMutex(): an ordinary mutex; locking it twice from the same task
 *        deadlocks. createRecursiveMutex(): the same task may lock it again
 *        (and must unlock it as often).
 *
 * Both return a new object the caller deletes.
 */
IMutex* createMutex();
IMutex* createRecursiveMutex();

} // namespace osal
} // namespace pva

#endif
