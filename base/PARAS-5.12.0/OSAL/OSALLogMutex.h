/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef OSAL_LOG_MUTEX_H_
#define OSAL_LOG_MUTEX_H_

/**
 * @file OSALLogMutex.h
 * @brief Lock that serialises console and log output (g_logMutex, PVA_LOG).
 *
 * An OSAL recursive mutex on every OS (FreeRTOS and uC/OS-III: a kernel
 * mutex, so a task waiting for the console blocks in the kernel, and the
 * scheduler can run the task that holds it). Usable before the scheduler
 * starts: g_logMutex is a static object, and until its constructor has run
 * (static storage is zero) or while the kernel is not yet running, lock()
 * and unlock() simply do nothing.
 *
 *   pva::osal::LogGuard g(g_logMutex);   // locked for this scope
 */

namespace pva {
namespace osal {

class IMutex;

/**
 * @brief The mutex around log output: one line at a time, from any task.
 *
 * Recursive, so logging while logging cannot deadlock.
 */
class LogMutex
{
public:
    LogMutex();
    ~LogMutex();
    void lock();
    void unlock();
private:
    LogMutex(const LogMutex&);
    LogMutex& operator=(const LogMutex&);
    IMutex* mutex_;
};

/** @brief Holds a LogMutex for its scope (as LockGuard). */
class LogGuard
{
public:
    /** @brief Lock `m` until this guard goes out of scope. */
    explicit LogGuard(LogMutex& m) : m_(m) { m_.lock(); }
    /** @brief Unlock the log mutex. */
    ~LogGuard() { m_.unlock(); }
private:
    LogGuard(const LogGuard&);
    LogGuard& operator=(const LogGuard&);
    LogMutex& m_;
};

} // namespace osal
} // namespace pva

#endif
