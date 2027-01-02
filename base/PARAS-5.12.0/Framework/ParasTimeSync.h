/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_TIME_SYNC_H
#define PARAS_TIME_SYNC_H
/**
 * @file ParasTimeSync.h
 * @brief SNTP client (RFC 4330 / RFC 5905 client mode) for targets without an
 *        OS clock service: FreeRTOS (ZynqMP boards, QEMU), uC/OS-III.
 *
 * It sets the IOC clock from an NTP server (chrony, ntpd, a GPS time server)
 * when the IOC starts, before the servers and TLS, then keeps it in step.
 *
 *   EPICS_TS_NTP_INET   NTP server, "address[:port]" (numeric IPv4; port 123).
 *                       Unset: no SNTP (the RTC or timeSet sets the clock).
 *   PARAS_NTP_WAIT      seconds iocInit waits for the first answer (default 10)
 *   PARAS_NTP_PERIOD    seconds between later updates (default 64; 0: once)
 *
 * On Linux and RTEMS the operating system owns the clock (chronyd, ntpd):
 * there the client only queries (ntpSync shows the offset) and never sets.
 * Portable: only OSAL sockets, tasks and time.
 */
#include "OSALTime.h"

#include <cstdint>
#include <string>

namespace paras {
namespace shell {
class CommandRegistry;
}
namespace timesync {

/** @brief One SNTP exchange. */
struct SntpResult
{
    pva::osal::TimeStamp time;  ///< server time at the moment the reply arrived
    double delayMs = 0;         ///< round trip minus the server's processing time
    double offsetMs = 0;        ///< server minus this clock (0 if this clock was unset)
    bool hadLocalTime = false;  ///< this clock was valid at the query
    int stratum = 0;
    std::string reference;      ///< reference ID: "GPS", "LOCL", or an IPv4 address
    uint64_t arrivalUs = 0;     ///< monotonicMicroseconds() when the reply arrived
};

/**
 * @brief Query "address[:port]" once.
 *
 * False with a reason: timeout, kiss-o'-death (the server's code, e.g. RATE or
 * DENY), unsynchronised server (leap 3), a reply that is not the answer to this
 * request.
 */
bool sntpQuery(const std::string& server, int timeoutMs, SntpResult& result, std::string& error);

/**
 * @brief Query and, where this target lets the IOC set its clock, set it.
 *
 * `set` tells whether the clock was set.
 */
bool syncOnce(const std::string& server, int timeoutMs, SntpResult& result, bool& set, std::string& error);

/**
 * @brief Ioc::start(), before the servers: if EPICS_TS_NTP_INET is set, wait up
 *        to PARAS_NTP_WAIT s for a first answer, set the clock, and start the
 *        update task.
 *
 * Never fails the IOC start: without an answer the clock stays as it was (and
 * TLS reports that it cannot check certificate dates).
 */
void startFromEnvironment();

/** @brief The ntpShow text. */
std::string report();

/** @brief Shell commands ntpShow and ntpSync [address[:port]]. */
void registerCommands(shell::CommandRegistry& registry);

/** @brief "2026-12-16 04:39:49.000123 UTC" */
std::string formatUtc(const pva::osal::TimeStamp& t);

} // namespace timesync
} // namespace paras

#endif
