// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file OSALTimeFreeRTOS.cpp
 * @brief OSAL time on FreeRTOS: monotonic ticks, sleeps and the wall clock
 *        (host clock in the POSIX simulator). Implements OSALTime.h.
 */
#include "OSALTime.h"
#include "OSALConfig.h"

#if OSAL_IS_FREERTOS

#if defined(__linux__) || defined(__APPLE__)
#include <time.h>
#endif

extern "C" {
#include "FreeRTOS.h"
#include "task.h"
}

namespace pva {
namespace osal {

/*
 * Tick-based wall clock.
 *
 * A 64-bit tick count is built from vTaskSetTimeOutState(), which returns
 * the tick count and the kernel's tick-overflow counter together, so the
 * clock stays correct across TickType_t wrap-around (49.7 days for a
 * 32-bit tick at 1 kHz) even if nothing reads it for longer than that.
 *
 * Time = calibration time + (ticks now - ticks at calibration).
 */

namespace {

TimeProvider g_provider = 0;
void* g_providerContext = 0;

bool g_calibrated = false;
int64_t g_baseSeconds = 0;
int32_t g_baseNanoseconds = 0;
uint64_t g_baseTicks = 0;

/**
 * @brief The tick count widened to 64 bits: FreeRTOS counts overflows in its
 *        timeout state, so a 32-bit tick counter does not wrap after 49 days.
 */
uint64_t ticks64()
{
    TimeOut_t state;
    vTaskSetTimeOutState(&state);

    const uint64_t ticks = static_cast<uint64_t>(state.xTimeOnEntering);
    if(sizeof(TickType_t) >= sizeof(uint64_t))
        return ticks;

    /* Only reached with a 16/32-bit TickType_t; the shift width is kept
     * below 64 so 64-bit targets (ZynqMP A53) compile without a warning. */
    const unsigned shift =
        (sizeof(TickType_t) >= sizeof(uint64_t)) ? 0u : 8u * sizeof(TickType_t);
    const uint64_t overflows =
        static_cast<uint64_t>(static_cast<UBaseType_t>(state.xOverflowCount));
    return (overflows << shift) | ticks;
}

/**
 * @brief True when `t` is a valid time: seconds not negative, nanoseconds
 *        0..999999999.
 */
bool validTime(const TimeStamp& t)
{
    return t.secondsPastEpoch >= 0 &&
           t.nanoseconds >= 0 && t.nanoseconds <= 999999999;
}

} // namespace

/**
 * @brief The current time: from the registered time provider if there is one,
 *        else the calibrated clock (the time set last plus the ticks since).
 *
 * On the POSIX simulator the host clock calibrates it once at first use.
 */
bool getCurrentTime(TimeStamp& now)
{
    TimeProvider provider;
    void* context;
    bool calibrated;
    int64_t baseSeconds;
    int32_t baseNanoseconds;
    uint64_t baseTicks;

    taskENTER_CRITICAL();
    provider = g_provider;
    context = g_providerContext;
    calibrated = g_calibrated;
    baseSeconds = g_baseSeconds;
    baseNanoseconds = g_baseNanoseconds;
    baseTicks = g_baseTicks;
    taskEXIT_CRITICAL();

    if(provider != 0)
    {
        TimeStamp t;
        if(!provider(t, context) || !validTime(t))
            return false;
        now = t;
        return true;
    }

    if(!calibrated)
    {
#if defined(__linux__) || defined(__APPLE__)
        /* FreeRTOS POSIX port: the "board" is a host process, so the host
         * clock plays the part of an RTC. Calibrate from it once; the clock
         * then runs on the tick count as on hardware, and timeSet still
         * works. On a real target this branch does not exist. */
        struct timespec host;
        if(clock_gettime(CLOCK_REALTIME, &host) == 0 &&
           setCurrentTime(TimeStamp(static_cast<int64_t>(host.tv_sec),
                                    static_cast<int32_t>(host.tv_nsec))))
            return getCurrentTime(now);
#endif
        return false;
    }

    const uint64_t elapsed = ticks64() - baseTicks;
    const uint64_t rate = static_cast<uint64_t>(configTICK_RATE_HZ);

    const uint64_t wholeSeconds = elapsed / rate;
    const uint64_t remainderTicks = elapsed % rate;
    const uint64_t extraNs = remainderTicks * 1000000000ULL / rate;

    int64_t seconds = baseSeconds + static_cast<int64_t>(wholeSeconds);
    uint64_t ns = static_cast<uint64_t>(baseNanoseconds) + extraNs;
    if(ns >= 1000000000ULL)
    {
        ns -= 1000000000ULL;
        ++seconds;
    }

    now.secondsPastEpoch = seconds;
    now.nanoseconds = static_cast<int32_t>(ns);
    return true;
}

void setTimeProvider(TimeProvider provider, void* context)
{
    taskENTER_CRITICAL();
    g_provider = provider;
    g_providerContext = context;
    taskEXIT_CRITICAL();
}

/** @brief Calibrate the clock: remember this time and the tick count now. */
bool setCurrentTime(const TimeStamp& now)
{
    if(!validTime(now))
        return false;

    const uint64_t ticks = ticks64();

    taskENTER_CRITICAL();
    g_baseSeconds = now.secondsPastEpoch;
    g_baseNanoseconds = now.nanoseconds;
    g_baseTicks = ticks;
    g_calibrated = true;
    taskEXIT_CRITICAL();
    return true;
}

bool timeAvailable()
{
    TimeStamp t;
    return getCurrentTime(t);
}

uint64_t monotonicMilliseconds()
{
    return ticks64() * 1000u / static_cast<uint64_t>(configTICK_RATE_HZ);
}

#if defined(PARAS_FREERTOS_A53_COUNTER) && defined(__aarch64__) && !defined(PARAS_FREERTOS_MONOTONIC_US)
/**
 * @brief ZynqMP: microseconds from the ARM generic timer (CNTPCT_EL0 at
 *        CNTFRQ_EL0, set up by the FSBL), instead of the 1 ms scheduler tick:
 *        durations shorter than a tick (a DMA transfer) are measured, not 0.
 */
static uint64_t a53CounterMicroseconds()
{
    uint64_t count, frequency;
    __asm volatile("isb; mrs %0, cntpct_el0" : "=r"(count)::"memory");
    __asm volatile("mrs %0, cntfrq_el0" : "=r"(frequency));
    if(frequency == 0)
        return ticks64() * 1000000u / static_cast<uint64_t>(configTICK_RATE_HZ);
    return (count / frequency) * 1000000u + (count % frequency) * 1000000u / frequency;
}
#define PARAS_FREERTOS_MONOTONIC_US a53CounterMicroseconds
#endif

uint64_t monotonicMicroseconds()
{
#ifdef PARAS_FREERTOS_MONOTONIC_US
    return static_cast<uint64_t>(PARAS_FREERTOS_MONOTONIC_US());
#else
    return ticks64() * 1000000u / static_cast<uint64_t>(configTICK_RATE_HZ);
#endif
}

} // namespace osal
} // namespace pva

#endif /* OSAL_IS_FREERTOS */
