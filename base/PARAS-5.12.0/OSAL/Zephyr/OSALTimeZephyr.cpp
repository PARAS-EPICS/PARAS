// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file OSALTimeZephyr.cpp
 * @brief OSAL time on Zephyr: monotonic time, sleeps and the wall clock.
 *        Implements OSALTime.h.
 */
#include "OSALTime.h"
#include "OSALConfig.h"

#if OSAL_IS_ZEPHYR

#include "OSALZephyr.h"

namespace pva {
namespace osal {

/*
 * Wall clock for Zephyr. Sources, in order:
 *  1. A registered time provider (timing system, FPGA counter, GPS/PTP).
 *  2. The PARAS clock, once calibrated by setCurrentTime(): from SNTP
 *     (e.g. sntp_simple() in the application's paras_time_init()), an RTC,
 *     or the shell's timeSet. It then advances with the kernel's monotonic
 *     counter: the 64-bit hardware cycle counter where the timer driver has
 *     one (CONFIG_TIMER_HAS_64BIT_CYCLE_COUNTER), else the tick count.
 * Before calibration there is no valid time (getCurrentTime() is false), as
 * on FreeRTOS: records keep timestamp 0 instead of a made-up date.
 *
 * This keeps the OSAL independent of Zephyr's POSIX clock options; an
 * application that runs its own clock (POSIX clock_gettime, the RTC API)
 * registers it with setTimeProvider().
 */

namespace {

struct k_spinlock g_timeLock;
TimeProvider g_provider = nullptr;
void* g_providerContext = nullptr;
bool g_calibrated = false;
TimeStamp g_base;                 /* wall time at g_baseNs */
uint64_t g_baseNs = 0;            /* monotonic ns at calibration */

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
 * @brief Monotonic nanoseconds since boot, at the best resolution available.
 */
uint64_t monotonicNanoseconds()
{
#ifdef CONFIG_TIMER_HAS_64BIT_CYCLE_COUNTER
    return k_cyc_to_ns_floor64(k_cycle_get_64());
#else
    return k_ticks_to_ns_floor64(static_cast<uint64_t>(k_uptime_ticks()));
#endif
}

} // namespace

/**
 * @brief The time from the registered provider, else the calibrated offset on
 *        the uptime.
 */
bool getCurrentTime(TimeStamp& now)
{
    k_spinlock_key_t key = k_spin_lock(&g_timeLock);
    const TimeProvider provider = g_provider;
    void* const context = g_providerContext;
    const bool calibrated = g_calibrated;
    const TimeStamp base = g_base;
    const uint64_t baseNs = g_baseNs;
    k_spin_unlock(&g_timeLock, key);

    if(provider != nullptr)
    {
        TimeStamp t;
        if(!provider(t, context) || !validTime(t))
            return false;
        now = t;
        return true;
    }

    if(!calibrated)
        return false;

    const uint64_t elapsed = monotonicNanoseconds() - baseNs;
    const uint64_t ns = static_cast<uint64_t>(base.nanoseconds) + elapsed % 1000000000u;
    now.secondsPastEpoch = base.secondsPastEpoch +
                           static_cast<int64_t>(elapsed / 1000000000u) +
                           static_cast<int64_t>(ns / 1000000000u);
    now.nanoseconds = static_cast<int32_t>(ns % 1000000000u);
    return true;
}

void setTimeProvider(TimeProvider provider, void* context)
{
    k_spinlock_key_t key = k_spin_lock(&g_timeLock);
    g_provider = provider;
    g_providerContext = context;
    k_spin_unlock(&g_timeLock, key);
}

/**
 * @brief Calibrates the PARAS clock: `now` is the wall time at this instant.
 */
bool setCurrentTime(const TimeStamp& now)
{
    if(!validTime(now))
        return false;
    const uint64_t at = monotonicNanoseconds();
    k_spinlock_key_t key = k_spin_lock(&g_timeLock);
    g_base = now;
    g_baseNs = at;
    g_calibrated = true;
    k_spin_unlock(&g_timeLock, key);
    return true;
}

bool timeAvailable()
{
    TimeStamp t;
    return getCurrentTime(t);
}

uint64_t monotonicMilliseconds()
{
    return static_cast<uint64_t>(k_uptime_get());
}

uint64_t monotonicMicroseconds()
{
    return monotonicNanoseconds() / 1000u;
}

} // namespace osal
} // namespace pva

#endif /* OSAL_IS_ZEPHYR */
