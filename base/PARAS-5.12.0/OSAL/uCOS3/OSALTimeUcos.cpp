// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file OSALTimeUcos.cpp
 * @brief OSAL time on uC/OS-III: monotonic ticks, sleeps and the wall clock.
 *        Implements OSALTime.h.
 */
#include "OSALTime.h"
#include "OSALConfig.h"

#if OSAL_IS_UCOS3

#include "OSALUcos.h"

#if defined(__linux__) || defined(__APPLE__)
#include <time.h>
#define PARAS_UCOS_HOST_CLOCK 1     /* POSIX simulator: a host process */
#endif

namespace pva {
namespace osal {

/*
 * Wall clock for uC/OS-III. Sources, in order:
 *  1. A registered time provider (timing system, FPGA counter, GPS/PTP).
 *  2. A clock calibrated by setCurrentTime() (SNTP, RTC, the shell's
 *     timeSet), advancing with the tick count. Resolution is one tick.
 *  3. POSIX simulator only: the host clock, read directly. The simulator's
 *     tick is coarse (10 ms at 100 Hz), so this keeps sub-microsecond
 *     timestamps until a clock is set explicitly.
 * On a target with neither 1 nor 2 there is no valid time.
 *
 * Ticks are extended to 64 bits by counting OS_TICK wrap-arounds. A 32-bit
 * tick wraps after 2^32 ticks (about 497 days at 100 Hz); the clock must be
 * read at least that often, which record processing does.
 */

namespace {

TimeProvider g_provider = 0;
void* g_providerContext = 0;

bool g_calibrated = false;
int64_t g_baseSeconds = 0;
int32_t g_baseNanoseconds = 0;
uint64_t g_baseTicks = 0;

OS_TICK g_lastTick = 0;
uint64_t g_tickHigh = 0;            /* wrap count << 32 */

/**
 * @brief True when `t` is a valid time: seconds not negative, nanoseconds
 *        0..999999999.
 */
bool validTime(const TimeStamp& t)
{
    return t.secondsPastEpoch >= 0 &&
           t.nanoseconds >= 0 && t.nanoseconds <= 999999999;
}

/** @brief Call with the scheduler locked. */
uint64_t ticks64Locked()
{
    OS_ERR err;
    const OS_TICK now = OSTimeGet(&err);
    if(sizeof(OS_TICK) >= sizeof(uint64_t))
        return static_cast<uint64_t>(now);
    if(now < g_lastTick)
        g_tickHigh += (static_cast<uint64_t>(1) << (8 * sizeof(OS_TICK)));
    g_lastTick = now;
    return g_tickHigh | static_cast<uint64_t>(now);
}

} // namespace

/**
 * @brief The time from the registered provider, else the calibrated clock (the
 *        time set last plus the ticks since); on the POSIX simulator the host
 *        clock.
 */
bool getCurrentTime(TimeStamp& now)
{
    TimeProvider provider;
    void* context;
    bool calibrated;
    int64_t baseSeconds;
    int32_t baseNanoseconds;
    uint64_t baseTicks;
    uint64_t ticks = 0;
    {
        ucos::SchedLock lock;
        provider = g_provider;
        context = g_providerContext;
        calibrated = g_calibrated;
        baseSeconds = g_baseSeconds;
        baseNanoseconds = g_baseNanoseconds;
        baseTicks = g_baseTicks;
        if(calibrated && ucos::kernelRunning())
            ticks = ticks64Locked();
    }

    if(provider != 0)
    {
        TimeStamp t;
        if(!provider(t, context) || !validTime(t))
            return false;
        now = t;
        return true;
    }

    if(calibrated)
    {
        const uint64_t elapsed = ticks >= baseTicks ? ticks - baseTicks : 0u;
        const uint64_t rate = static_cast<uint64_t>(OS_CFG_TICK_RATE_HZ);
        int64_t seconds = baseSeconds + static_cast<int64_t>(elapsed / rate);
        uint64_t ns = static_cast<uint64_t>(baseNanoseconds) +
                      (elapsed % rate) * 1000000000ULL / rate;
        if(ns >= 1000000000ULL)
        {
            ns -= 1000000000ULL;
            ++seconds;
        }
        now.secondsPastEpoch = seconds;
        now.nanoseconds = static_cast<int32_t>(ns);
        return true;
    }

#ifdef PARAS_UCOS_HOST_CLOCK
    struct timespec host;
    if(clock_gettime(CLOCK_REALTIME, &host) == 0)
    {
        now.secondsPastEpoch = static_cast<int64_t>(host.tv_sec);
        now.nanoseconds = static_cast<int32_t>(host.tv_nsec);
        return true;
    }
#endif
    return false;
}

void setTimeProvider(TimeProvider provider, void* context)
{
    ucos::SchedLock lock;
    g_provider = provider;
    g_providerContext = context;
}

bool setCurrentTime(const TimeStamp& now)
{
    if(!validTime(now) || !ucos::kernelRunning())
        return false;
    ucos::SchedLock lock;
    g_baseTicks = ticks64Locked();
    g_baseSeconds = now.secondsPastEpoch;
    g_baseNanoseconds = now.nanoseconds;
    g_calibrated = true;
    return true;
}

bool timeAvailable()
{
    TimeStamp t;
    return getCurrentTime(t);
}

uint64_t monotonicMilliseconds()
{
    uint64_t ticks = 0;
    {
        ucos::SchedLock lock;
        if(ucos::kernelRunning())
            ticks = ticks64Locked();
    }
    return ticks * 1000u / static_cast<uint64_t>(OS_CFG_TICK_RATE_HZ);
}

uint64_t monotonicMicroseconds()
{
#ifdef PARAS_UCOS_MONOTONIC_US
    return static_cast<uint64_t>(PARAS_UCOS_MONOTONIC_US());
#else
    uint64_t ticks = 0;
    {
        ucos::SchedLock lock;
        if(ucos::kernelRunning())
            ticks = ticks64Locked();
    }
    return ticks * 1000000u / static_cast<uint64_t>(OS_CFG_TICK_RATE_HZ);
#endif
}

} // namespace osal
} // namespace pva

#endif /* OSAL_IS_UCOS3 */
