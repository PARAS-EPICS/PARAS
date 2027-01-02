// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file OSALTimeLinux.cpp
 * @brief Wall-clock time for timestamps and the monotonic clock for durations;
 *        what each source is and their order is explained in OSALTime.h.
 *
 * Linux: CLOCK_REALTIME (kept by the OS, e.g. NTP or PTP, so setCurrentTime()
 * refuses) and CLOCK_MONOTONIC.
 */
#include "OSALTime.h"
#include "OSALConfig.h"

#if OSAL_IS_LINUX

#include <mutex>
#include <time.h>

namespace pva {
namespace osal {

namespace {
std::mutex g_providerMutex;
TimeProvider g_provider = 0;
void* g_providerContext = 0;

/**
 * @brief True when `t` is a valid time: seconds not negative, nanoseconds
 *        0..999999999.
 */
bool validTime(const TimeStamp& t)
{
    return t.secondsPastEpoch >= 0 &&
           t.nanoseconds >= 0 && t.nanoseconds <= 999999999;
}
}

/** @brief The time from the registered provider, else CLOCK_REALTIME. */
bool getCurrentTime(TimeStamp& now)
{
    TimeProvider provider;
    void* context;
    {
        std::lock_guard<std::mutex> lock(g_providerMutex);
        provider = g_provider;
        context = g_providerContext;
    }

    if(provider != 0)
    {
        TimeStamp t;
        if(!provider(t, context) || !validTime(t))
            return false;
        now = t;
        return true;
    }

    struct timespec ts;
    if(clock_gettime(CLOCK_REALTIME, &ts) != 0)
        return false;

    now.secondsPastEpoch = static_cast<int64_t>(ts.tv_sec);
    now.nanoseconds = static_cast<int32_t>(ts.tv_nsec);
    return true;
}

void setTimeProvider(TimeProvider provider, void* context)
{
    std::lock_guard<std::mutex> lock(g_providerMutex);
    g_provider = provider;
    g_providerContext = context;
}

bool setCurrentTime(const TimeStamp& now)
{
    (void)now;
    return false;   /* the Linux system clock is managed by the OS */
}

bool timeAvailable()
{
    TimeStamp t;
    return getCurrentTime(t);
}

uint64_t monotonicMilliseconds()
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return static_cast<uint64_t>(t.tv_sec) * 1000u + static_cast<uint64_t>(t.tv_nsec) / 1000000u;
}

uint64_t monotonicMicroseconds()
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return static_cast<uint64_t>(t.tv_sec) * 1000000u + static_cast<uint64_t>(t.tv_nsec) / 1000u;
}

} // namespace osal
} // namespace pva

#endif /* OSAL_IS_LINUX */
