// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file PVALogGlobals.cpp
 * @brief The global log level (g_logLevel, chosen with -DPARAS_LOG_LEVEL) and
 *        the recursive mutex that keeps log lines whole.
 */
#include "OSALMutex.h"
#include "PVA/PVALog.h"
#include "PVA/PVALogC.h"

#include <cstdarg>
#include <cstdio>

/*
 * Log level: 0 ERROR, 1 WARN (default), 2 INFO (start-up and record
 * loading), 3 DEBUG (per-message protocol and processing traces), 4 TRACE,
 * 5 NO_DEBUG (silent). Choose it at build time with -DPARAS_LOG_LEVEL=<n>,
 * e.g. make OS=RTEMS RTEMS_APP_DEFINES='-DPARAS_LOG_LEVEL=2', or set
 * g_logLevel at run time. Being a static initializer, the build-time level
 * applies from the first message, including C start-up code.
 */
#ifndef PARAS_LOG_LEVEL
#define PARAS_LOG_LEVEL 1
#endif
LogLevel g_logLevel = static_cast<LogLevel>(PARAS_LOG_LEVEL);
pva::osal::LogMutex g_logMutex;

namespace pva {
namespace osal {

/** @brief Recursive, so a log line written while logging cannot deadlock. */
LogMutex::LogMutex() : mutex_(createRecursiveMutex()) {}
/** @brief Frees the mutex. */
LogMutex::~LogMutex() { delete mutex_; mutex_ = 0; }
/** @brief Take the log mutex (nothing if it could not be made). */
void LogMutex::lock() { if(mutex_ != 0) mutex_->lock(); }
/** @brief Release the log mutex. */
void LogMutex::unlock() { if(mutex_ != 0) mutex_->unlock(); }

} // namespace osal
} // namespace pva

/**
 * @brief C interface of the log (PVALogC.h): print a printf-style line at
 *        `level` if the log level shows it, under the log mutex, and flush.
 */
extern "C" void paras_log(int level, const char *format, ...)
{
    if(g_logLevel == LogLevel::NO_DEBUG ||
       level > static_cast<int>(g_logLevel))
        return;

    pva::osal::LogGuard lock(g_logMutex);
    va_list args;
    va_start(args, format);
    std::vprintf(format, args);
    va_end(args);
    std::printf("\n");
    std::fflush(stdout);
}
