// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file OSALTimeRtems.cpp
 * @brief OSAL time on RTEMS: monotonic time, sleeps and the wall clock.
 *        Implements OSALTime.h.
 */
#include "OSALTime.h"
#include "OSALConfig.h"

#if OSAL_IS_RTEMS

#include "OSALRtems.h"

#include <time.h>

namespace pva {
namespace osal {

/*
 * Wall clock for RTEMS. Sources, in order:
 *  1. A registered time provider (timing system, FPGA counter, GPS/PTP).
 *  2. The RTEMS time of day, once it has been set: by setCurrentTime()
 *     (the shell's timeSet), an RTC driver, or NTP (libbsd ntpd). It is a
 *     real nanosecond clock (rtems_clock_get_realtime), not tick based.
 * Before the time of day is set there is no valid time; RTEMS would report
 * its default date (1988), which must not end up in record timestamps.
 */

namespace {

RTEMS_INTERRUPT_LOCK_DEFINE(static, g_timeLock, "PARAS time")

TimeProvider g_provider = 0;
void* g_providerContext = 0;
volatile bool g_todSet = false;

/**
 * @brief True when `t` is a valid time: seconds not negative, nanoseconds
 *        0..999999999.
 */
bool validTime(const TimeStamp& t)
{
    return t.secondsPastEpoch >= 0 &&
           t.nanoseconds >= 0 && t.nanoseconds <= 999999999;
}

/**
 * @brief The time of day stays set once it has been set, so remember it and
 *        avoid the conversion in rtems_clock_get_tod() on every timestamp.
 */
bool todIsSet()
{
    if(g_todSet)
        return true;
    rtems_time_of_day tod;
    if(rtems_clock_get_tod(&tod) == RTEMS_SUCCESSFUL)
    {
        g_todSet = true;
        return true;
    }
    return false;
}

} // namespace

/**
 * @brief The time from the registered provider, else the RTEMS real-time clock
 *        (no valid time until the time of day has been set).
 */
bool getCurrentTime(TimeStamp& now)
{
    rtems_interrupt_lock_context lockContext;
    rtems_interrupt_lock_acquire(&g_timeLock, &lockContext);
    const TimeProvider provider = g_provider;
    void* const context = g_providerContext;
    rtems_interrupt_lock_release(&g_timeLock, &lockContext);

    if(provider != 0)
    {
        TimeStamp t;
        if(!provider(t, context) || !validTime(t))
            return false;
        now = t;
        return true;
    }

    if(!todIsSet())
        return false;

    struct timespec ts;
    rtems_clock_get_realtime(&ts);
    now.secondsPastEpoch = static_cast<int64_t>(ts.tv_sec);
    now.nanoseconds = static_cast<int32_t>(ts.tv_nsec);
    return true;
}

void setTimeProvider(TimeProvider provider, void* context)
{
    rtems_interrupt_lock_context lockContext;
    rtems_interrupt_lock_acquire(&g_timeLock, &lockContext);
    g_provider = provider;
    g_providerContext = context;
    rtems_interrupt_lock_release(&g_timeLock, &lockContext);
}

/**
 * @brief Sets the RTEMS time of day.
 *
 * RTEMS rejects dates before 1988-01-01.
 */
bool setCurrentTime(const TimeStamp& now)
{
    if(!validTime(now))
        return false;
    struct timespec ts;
    ts.tv_sec = static_cast<time_t>(now.secondsPastEpoch);
    ts.tv_nsec = static_cast<long>(now.nanoseconds);
    if(clock_settime(CLOCK_REALTIME, &ts) != 0)
        return false;
    g_todSet = true;
    return true;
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

#endif /* OSAL_IS_RTEMS */
