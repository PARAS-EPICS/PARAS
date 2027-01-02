// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file OSALMutexLinux.cpp
 * @brief Linux mutexes (OSALMutex.h): std::mutex, and std::recursive_mutex for
 *        createRecursiveMutex().
 *
 * No priority inheritance here (to-do #126); on Linux the IOC normally runs
 * time-shared, so that rarely matters.
 */
#include "OSALMutex.h"
#include "OSALConfig.h"

#if OSAL_IS_LINUX

#include <mutex>

namespace pva {
namespace osal {

/** @brief IMutex on std::mutex (no priority inheritance). */
class LinuxMutex : public IMutex
{
public:

    LinuxMutex() = default;

    ~LinuxMutex() override = default;


    void lock() override
    {
        mutex_.lock();
    }


    void unlock() override
    {
        mutex_.unlock();
    }

    bool tryLock() override { return mutex_.try_lock(); }


private:

    std::mutex mutex_;
};


/** @brief IMutex on std::recursive_mutex. */
class LinuxRecursiveMutex : public IMutex
{
public:
    void lock() override { mutex_.lock(); }
    void unlock() override { mutex_.unlock(); }
    bool tryLock() override { return mutex_.try_lock(); }
private:
    std::recursive_mutex mutex_;
};

IMutex* createMutex()
{
    return new LinuxMutex();
}
IMutex* createRecursiveMutex()
{
    return new LinuxRecursiveMutex();
}

} // namespace osal
} // namespace pva

#endif
