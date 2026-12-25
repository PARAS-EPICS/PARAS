/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef OSAL_MUTEX_H_
#define OSAL_MUTEX_H_

namespace pva {
namespace osal {

class IMutex
{
public:
    virtual ~IMutex() = default;

    virtual void lock() = 0;
    virtual void unlock() = 0;
    /* Take the mutex only if it is free now; true when taken (then unlock()
     * it). Never blocks. Used for bounded waits, e.g. port ownership. */
    virtual bool tryLock() = 0;
};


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


IMutex* createMutex();
IMutex* createRecursiveMutex();

} // namespace osal
} // namespace pva

#endif
