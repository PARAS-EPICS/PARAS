/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef OSAL_TIME_H_
#define OSAL_TIME_H_

/**
 * @file OSALTime.h
 * @brief Wall-clock time for record timestamps.
 *
 * secondsPastEpoch/nanoseconds use the POSIX epoch (1970-01-01 UTC), as
 * the pvData time_t structure does.
 *
 * Sources, in order:
 *  1. A time provider registered with setTimeProvider(): e.g. a timing
 *     system, GPS/PTP, or an FPGA timestamp counter. Used on any OS.
 *  2. Otherwise the OS default:
 *     - Linux:    clock_gettime(CLOCK_REALTIME).
 *     - FreeRTOS: there is no wall clock. setCurrentTime() calibrates one
 *       (from SNTP, an RTC, or the IOC shell); it then advances with the
 *       FreeRTOS tick count, at tick resolution (1 ms at 1 kHz). Before
 *       calibration getCurrentTime() returns false. Exception: the FreeRTOS
 *       POSIX port (a host process) calibrates itself from the host clock
 *       on first use.
 *
 * All functions are thread-safe. The provider is called from record
 * processing (scanner, PUT, I/O Intr tasks), possibly concurrently, so it
 * must be fast, non-blocking and thread-safe, and must not be called
 * from an ISR through this API.
 */

#include <stdint.h>

namespace pva {
namespace osal {

/**
 * @brief EPICS time stamps are wall-clock time (UTC).
 *
 * For measuring durations use monotonicMilliseconds()/monotonicMicroseconds()
 * instead: they never jump when the wall clock is set.
 */
struct TimeStamp
{
    int64_t secondsPastEpoch;
    int32_t nanoseconds;       /* 0 .. 999999999 */

    /** @brief Time zero (1970-01-01, the POSIX epoch). */
    TimeStamp() : secondsPastEpoch(0), nanoseconds(0) {}
    /** @brief `s` seconds and `ns` nanoseconds past the POSIX epoch. */
    TimeStamp(int64_t s, int32_t ns) : secondsPastEpoch(s), nanoseconds(ns) {}
};

/**
 * @brief Returns true and fills `now` with a valid time; false if none is
 *        available.
 */
typedef bool (*TimeProvider)(TimeStamp& now, void* context);

/**
 * @brief Current time.
 *
 * False if no valid time is available (see above).
 */
bool getCurrentTime(TimeStamp& now);

/**
 * @brief Register a custom time source; pass 0 to return to the OS default.
 */
void setTimeProvider(TimeProvider provider, void* context);

/**
 * @brief Set the OS default clock.
 *
 * FreeRTOS: calibrates the tick-based clock and returns true. Linux: the system
 * clock belongs to the OS (NTP/PTP), so this returns false and changes nothing.
 * Rejects nanoseconds outside 0..999999999 and negative seconds.
 */
bool setCurrentTime(const TimeStamp& now);

/** @brief True when getCurrentTime() would currently succeed. */
bool timeAvailable();

/**
 * @brief Milliseconds from an arbitrary start, never going backwards and not
 *        affected by setting the wall clock: for timeouts and intervals.
 *
 * Linux and RTEMS: CLOCK_MONOTONIC; FreeRTOS and uC/OS-III: the kernel tick
 * count (resolution one tick); Zephyr: k_uptime_get().
 */
uint64_t monotonicMilliseconds();

/**
 * @brief Microseconds on the same kind of clock, for measuring latencies.
 *
 * Linux and RTEMS: CLOCK_MONOTONIC. FreeRTOS and uC/OS-III: the BSP's
 * free-running timer if it defines PARAS_FREERTOS_MONOTONIC_US() /
 * PARAS_UCOS_MONOTONIC_US() (on Zynq-7000, the 64-bit global timer:
 * XTime_GetTime() * 1e6 / COUNTS_PER_SECOND), otherwise the tick count
 * (resolution one tick).
 */
uint64_t monotonicMicroseconds();

} // namespace osal
} // namespace pva

#endif /* OSAL_TIME_H_ */
