// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ParasTimeSync.cpp
 * @brief SNTP client: see ParasTimeSync.h.
 *
 * One request is a 48-byte NTPv4 client packet (RFC 5905, mode 3) whose
 * transmit timestamp is a nonce. A reply is accepted only when it comes from
 * the server's address and port, is a server reply (mode 4), echoes the
 * nonce as its origin timestamp, and the server is synchronised (leap
 * indicator not 3, stratum 1..15). Stratum 0 is a kiss-o'-death: its code
 * (RATE, DENY, RSTR) is reported and the clock is left alone.
 *
 * Time at arrival = server transmit time + delay / 2, where
 * delay = (local round trip, monotonic clock) - (server transmit - receive).
 * The local wall clock plays no part, so this works when it is unset.
 */
#include "ParasTimeSync.h"

#include "paras_config.h"

#include "OSALMutex.h"
#include "OSALSocket.h"
#include "OSALTask.h"
#include "OSALTime.h"
#include "PVALog.h"
#if PARAS_SHELL
#include "Shell/CommandRegistry.h"
#endif

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

namespace paras {
namespace timesync {

namespace {

const uint32_t kNtpToUnix = 2208988800u;     ///< 1900-01-01 to 1970-01-01, seconds
const int kPacketSize = 48;

/* ---- helpers ------------------------------------------------------------- */

/** @brief A big-endian 32-bit value. */
uint32_t get32(const uint8_t* p)
{
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
}

/** @brief Store a 32-bit value big-endian. */
void put32(uint8_t* p, uint32_t v)
{
    p[0] = static_cast<uint8_t>(v >> 24);
    p[1] = static_cast<uint8_t>(v >> 16);
    p[2] = static_cast<uint8_t>(v >> 8);
    p[3] = static_cast<uint8_t>(v);
}

/** @brief A big-endian 64-bit value (an NTP timestamp). */
uint64_t get64(const uint8_t* p) { return (static_cast<uint64_t>(get32(p)) << 32) | get32(p + 4); }

/**
 * @brief NTP timestamp (seconds since 1900, 32.32) to nanoseconds since 1970.
 *        Era 0 ends in 2036; a seconds field below 2^31 is taken as era 1.
 */
int64_t ntpToUnixNs(uint64_t ntp)
{
    const uint32_t sec = static_cast<uint32_t>(ntp >> 32);
    const uint32_t frac = static_cast<uint32_t>(ntp);
    int64_t s = static_cast<int64_t>(sec) - kNtpToUnix;
    if(sec < 0x80000000u)
        s += 4294967296LL;                       // era 1 (2036 onwards)
    const int64_t ns = static_cast<int64_t>((static_cast<uint64_t>(frac) * 1000000000ULL) >> 32);
    return s * 1000000000LL + ns;
}

/**
 * @brief Nanoseconds since the POSIX epoch as a TimeStamp (negative remainders
 *        normalised).
 */
pva::osal::TimeStamp fromNs(int64_t ns)
{
    int64_t s = ns / 1000000000LL;
    int64_t r = ns % 1000000000LL;
    if(r < 0)
    {
        r += 1000000000LL;
        --s;
    }
    return pva::osal::TimeStamp(s, static_cast<int32_t>(r));
}

/** @brief A TimeStamp as nanoseconds since the POSIX epoch. */
int64_t toNs(const pva::osal::TimeStamp& t)
{
    return t.secondsPastEpoch * 1000000000LL + t.nanoseconds;
}

/**
 * @brief "a.b.c.d[:port]": numeric IPv4 only, so the reply's source can be
 *        checked against it (no resolver on the boards).
 */
bool parseServer(const std::string& text, std::string& address, uint16_t& port, std::string& error)
{
    std::string host = text;
    port = 123;
    const std::size_t colon = text.rfind(':');
    if(colon != std::string::npos)
    {
        host = text.substr(0, colon);
        const std::string p = text.substr(colon + 1);
        char* end = 0;
        const long v = std::strtol(p.c_str(), &end, 10);
        if(p.empty() || *end != '\0' || v < 1 || v > 65535)
        {
            error = "bad port in \"" + text + "\"";
            return false;
        }
        port = static_cast<uint16_t>(v);
    }
    unsigned a, b, c, d;
    char extra;
    if(std::sscanf(host.c_str(), "%u.%u.%u.%u%c", &a, &b, &c, &d, &extra) != 4 || a > 255 || b > 255 || c > 255 ||
       d > 255)
    {
        error = "\"" + text + "\" is not a numeric IPv4 address[:port]";
        return false;
    }
    char canon[16];
    std::snprintf(canon, sizeof canon, "%u.%u.%u.%u", a, b, c, d);
    address = canon;
    return true;
}

/**
 * @brief The reference id of an SNTP reply as text: four ASCII letters for
 *        stratum 0 and 1, an IPv4 address otherwise.
 */
std::string referenceText(const uint8_t* p, int stratum)
{
    if(stratum == 1 || stratum == 0)
    {
        std::string s;
        for(int i = 0; i < 4 && p[i] != 0; ++i)
            s += (p[i] >= 32 && p[i] < 127) ? static_cast<char>(p[i]) : '?';
        return s;
    }
    char b[16];
    std::snprintf(b, sizeof b, "%u.%u.%u.%u", p[0], p[1], p[2], p[3]);
    return b;
}

/**
 * @brief The environment variable `name` as an integer of at least `minimum`,
 *        or `fallback`.
 */
int envInt(const char* name, int fallback, int minimum)
{
    const char* v = std::getenv(name);
    if(v == 0 || *v == '\0')
        return fallback;
    char* end = 0;
    const long n = std::strtol(v, &end, 10);
    if(*end != '\0' || n < minimum || n > 86400)
    {
        PVA_LOG(LogLevel::WARN, "NTP: %s=%s ignored (%d..86400); using %d", name, v, minimum, fallback);
        return fallback;
    }
    return static_cast<int>(n);
}

uint32_t g_nonce = 0x5A3C0F1Eu;

/* ---- state for ntpShow --------------------------------------------------- */

/**
 * @brief The SNTP client's state for ntpShow: server, period, counters and the
 *        last result.
 */
struct State
{
    pva::osal::IMutex* mutex = 0;
    std::string server;
    int periodS = 0;
    bool running = false;          ///< update task started
    bool osOwnsClock = false;
    unsigned successes = 0, failures = 0, consecutiveFailures = 0;
    bool haveLast = false;
    SntpResult last;
    pva::osal::TimeStamp lastSetAt;
    bool lastSet = false;
    std::string lastError;
};

/** @brief The state (made on first use). */
State& state()
{
    static State s;
    if(s.mutex == 0)
        s.mutex = pva::osal::createMutex();
    return s;
}

/** @brief Holds the state mutex for its scope. */
class Lock
{
public:
    /** @brief Take the mutex. */
    Lock() : m_(state().mutex) { if(m_) m_->lock(); }
    /** @brief Release the mutex. */
    ~Lock() { if(m_) m_->unlock(); }
private:
    pva::osal::IMutex* m_;
};

/**
 * @brief Keep the outcome of one SNTP exchange for ntpShow (successes, failures
 *        in a row, the last offset and error).
 */
void record(bool ok, const SntpResult& r, bool set, const std::string& error)
{
    Lock l;
    State& s = state();
    if(ok)
    {
        ++s.successes;
        s.consecutiveFailures = 0;
        s.haveLast = true;
        s.last = r;
        s.lastSet = set;
        if(set)
            pva::osal::getCurrentTime(s.lastSetAt);
        else
            s.osOwnsClock = true;
    }
    else
    {
        ++s.failures;
        ++s.consecutiveFailures;
        s.lastError = error;
    }
}

/**
 * @brief Keep the clock in step: ask the server every periodS seconds; after a
 *        failure retry sooner (10 s) but never faster than the period.
 *
 * Changes of state (lost, answering again) are logged once.
 */
void updateLoop(std::string server, int periodS)
{
    bool failing = false;
    for(;;)
    {
        unsigned consecutive;
        {
            Lock l;
            consecutive = state().consecutiveFailures;
        }
        // after a failure retry sooner (10 s), but never faster than the period
        const int waitS = consecutive > 0 && periodS > 10 ? 10 : periodS;
        pva::osal::sleepMilliseconds(static_cast<uint32_t>(waitS) * 1000u);

        SntpResult r;
        bool set = false;
        std::string error;
        const bool ok = syncOnce(server, 1000, r, set, error);
        record(ok, r, set, error);
        if(ok && !set)
        {
            PVA_LOG(LogLevel::INFO, "NTP: the operating system keeps this clock; updates stop");
            break;
        }
        if(!ok && !failing)
            PVA_LOG(LogLevel::WARN, "NTP: %s: %s (retrying)", server.c_str(), error.c_str());
        else if(ok && failing)
            PVA_LOG(LogLevel::WARN, "NTP: %s answers again, offset %+.3f ms", server.c_str(), r.offsetMs);
        failing = !ok;
    }
    Lock l;
    state().running = false;
}

} // namespace

/* ---- public ---------------------------------------------------------------- */

std::string formatUtc(const pva::osal::TimeStamp& t)
{
    // civil date from days since 1970 (H. Hinnant's algorithm)
    int64_t days = t.secondsPastEpoch / 86400;
    int64_t sod = t.secondsPastEpoch % 86400;
    if(sod < 0)
    {
        sod += 86400;
        --days;
    }
    days += 719468;
    const int64_t era = (days >= 0 ? days : days - 146096) / 146097;
    const int64_t doe = days - era * 146097;
    const int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const int64_t mp = (5 * doy + 2) / 153;
    const int64_t d = doy - (153 * mp + 2) / 5 + 1;
    const int64_t m = mp < 10 ? mp + 3 : mp - 9;
    const int64_t y = yoe + era * 400 + (m <= 2 ? 1 : 0);
    char b[96];
    std::snprintf(b, sizeof b, "%04lld-%02lld-%02lld %02lld:%02lld:%02lld.%06ld UTC", static_cast<long long>(y),
                  static_cast<long long>(m), static_cast<long long>(d), static_cast<long long>(sod / 3600),
                  static_cast<long long>((sod / 60) % 60), static_cast<long long>(sod % 60),
                  static_cast<long>(t.nanoseconds / 1000));
    return b;
}

/**
 * @brief SNTP (simple NTP): send one 48-byte request by UDP to port 123; the
 *        reply carries the server's receive and transmit times.
 *
 * With our send and receive times, offset = ((t2 - t1) + (t3 - t4)) / 2 is how
 * far our clock is off, and the delay is the round trip minus the server's
 * time. Boards without a battery-backed clock use this to get EPICS time
 * stamps.
 */
bool sntpQuery(const std::string& server, int timeoutMs, SntpResult& result, std::string& error)
{
    std::string address;
    uint16_t port = 123;
    if(!parseServer(server, address, port, error))
        return false;

    std::unique_ptr<pva::osal::IUdpSocket> socket(pva::osal::createUdpSocket());
    if(!socket || !socket->bind(0))
    {
        error = "cannot open a UDP socket";
        return false;
    }
    if(!socket->setReceiveTimeoutMilliseconds(timeoutMs < 100 ? 100 : timeoutMs))
    {
        error = "this platform cannot time out a UDP receive";
        return false;
    }

    uint8_t request[kPacketSize];
    std::memset(request, 0, sizeof request);
    request[0] = (0u << 6) | (4u << 3) | 3u;   // leap 0, version 4, mode 3 (client)
    const uint64_t t1 = pva::osal::monotonicMicroseconds();
    const uint32_t nonceHigh = static_cast<uint32_t>(t1) ^ 0x9E3779B9u;
    const uint32_t nonceLow = ++g_nonce * 2654435761u;
    put32(request + 40, nonceHigh);
    put32(request + 44, nonceLow);
    const uint64_t nonce = (static_cast<uint64_t>(nonceHigh) << 32) | nonceLow;

    if(socket->sendTo(request, sizeof request, address.c_str(), port) != kPacketSize)
    {
        error = "cannot send to " + address;
        return false;
    }

    const uint64_t deadline = pva::osal::monotonicMilliseconds() + static_cast<uint64_t>(timeoutMs);
    uint8_t reply[128];
    for(;;)
    {
        char from[48] = { 0 };
        uint16_t fromPort = 0;
        const int n = socket->receiveFrom(reply, sizeof reply, from, sizeof from, fromPort);
        const uint64_t t4 = pva::osal::monotonicMicroseconds();
        if(n >= kPacketSize && fromPort == port && address == from && get64(reply + 24) == nonce)
        {
            const int leap = reply[0] >> 6;
            const int version = (reply[0] >> 3) & 7;
            const int mode = reply[0] & 7;
            const int stratum = reply[1];
            result.stratum = stratum;
            result.reference = referenceText(reply + 12, stratum);
            if(mode != 4 || version < 3)
            {
                error = "not an NTP server reply";
                return false;
            }
            if(leap == 3 || stratum > 15)
            {
                error = "the server is not synchronised itself (chrony: a source, or \"local stratum 10\")";
                return false;
            }
            if(stratum == 0)
            {
                error = "kiss-o'-death " + result.reference + " (the server refuses: check its allow/ratelimit)";
                return false;
            }
            const uint64_t t2 = get64(reply + 32);
            const uint64_t t3 = get64(reply + 40);
            if(t3 == 0)
            {
                error = "the reply has no transmit time";
                return false;
            }
            const int64_t serverNs = ntpToUnixNs(t3) - ntpToUnixNs(t2);
            int64_t delayNs = static_cast<int64_t>(t4 - t1) * 1000 - serverNs;
            if(delayNs < 0)
                delayNs = 0;
            const int64_t arrivalNs = ntpToUnixNs(t3) + delayNs / 2;
            result.time = fromNs(arrivalNs);
            result.arrivalUs = t4;
            result.delayMs = static_cast<double>(delayNs) / 1e6;
            pva::osal::TimeStamp local;
            result.hadLocalTime = pva::osal::getCurrentTime(local);
            const int64_t sinceArrivalNs = static_cast<int64_t>(pva::osal::monotonicMicroseconds() - t4) * 1000;
            result.offsetMs =
                result.hadLocalTime ? static_cast<double>(arrivalNs + sinceArrivalNs - toNs(local)) / 1e6 : 0.0;
            return true;
        }
        // anything else (a stray or forged datagram, a timeout slice): keep waiting
        if(pva::osal::monotonicMilliseconds() >= deadline)
        {
            error = "no answer from " + address + ":" + std::to_string(port) + " within " +
                    std::to_string(timeoutMs) + " ms";
            return false;
        }
        if(n <= 0)
            pva::osal::sleepMilliseconds(10);
    }
}

bool syncOnce(const std::string& server, int timeoutMs, SntpResult& result, bool& set, std::string& error)
{
    set = false;
    if(!sntpQuery(server, timeoutMs, result, error))
        return false;
    // server time now = time at arrival + what the monotonic clock has run since
    const int64_t sinceNs = static_cast<int64_t>(pva::osal::monotonicMicroseconds() - result.arrivalUs) * 1000;
    set = pva::osal::setCurrentTime(fromNs(toNs(result.time) + sinceNs));
    return true;
}

/**
 * @brief At IOC start: with EPICS_TS_NTP_INET set, get the time from that
 *        server (retrying up to PARAS_NTP_WAIT s for the first answer, the link
 *        may still be coming up) and keep it in step every PARAS_NTP_PERIOD s.
 *
 * On an OS that keeps its own clock nothing is set.
 */
void startFromEnvironment()
{
    const char* env = std::getenv("EPICS_TS_NTP_INET");
    if(env == 0 || *env == '\0')
        return;
    const std::string server = env;
    const int waitS = envInt("PARAS_NTP_WAIT", 10, 0);
    const int periodS = envInt("PARAS_NTP_PERIOD", 64, 0);
    {
        // a new start: what an earlier start found no longer applies
        Lock l;
        State& s = state();
        s.server = server;
        s.periodS = periodS;
        s.osOwnsClock = false;
        s.successes = s.failures = s.consecutiveFailures = 0;
        s.haveLast = false;
        s.lastSet = false;
        s.lastError.clear();
    }

    // first answer: retry for up to PARAS_NTP_WAIT s (the link may still be negotiating)
    const uint64_t deadline = pva::osal::monotonicMilliseconds() + static_cast<uint64_t>(waitS) * 1000u;
    SntpResult r;
    bool set = false, ok = false;
    std::string error;
    for(;;)
    {
        ok = syncOnce(server, 1000, r, set, error);
        record(ok, r, set, error);
        if(ok || error.find("kiss") != std::string::npos || error.find("numeric") != std::string::npos ||
           error.find("port") != std::string::npos || error.find("platform") != std::string::npos ||
           pva::osal::monotonicMilliseconds() >= deadline)
            break;
        pva::osal::sleepMilliseconds(1000);
    }

    if(ok && set)
    {
        char step[48] = "";
        if(r.hadLocalTime)
            std::snprintf(step, sizeof step, ", step %+.3f ms", r.offsetMs);
        /* once per start, at the default level (as SPVA reports its identity) */
        PVA_LOG(LogLevel::WARN, "NTP: clock set from %s: %s (stratum %d, ref %s, delay %.2f ms%s)", server.c_str(),
                formatUtc(r.time).c_str(), r.stratum, r.reference.c_str(), r.delayMs, step);
    }
    else if(ok)
    {
        PVA_LOG(LogLevel::INFO, "NTP: %s answers, offset %+.3f ms; the operating system keeps this clock", server.c_str(),
                r.offsetMs);
        return;                                   // nothing to keep in step
    }
    else
        PVA_LOG(LogLevel::ERROR, "NTP: no time from %s: %s; the clock stays %s", server.c_str(), error.c_str(),
                pva::osal::timeAvailable() ? "as it was" : "unset (timeSet, or check the server)");

    if(periodS == 0)
        return;
    pva::osal::ITask* task = pva::osal::createTask([server, periodS]() { updateLoop(server, periodS); }, "NTPSync", 0,
                                                   pva::osal::kPriorityNetworkLow);
    if(task == 0 || !task->startDetached())
        PVA_LOG(LogLevel::ERROR, "NTP: cannot start the update task");
    else
    {
        Lock l;
        state().running = true;
    }
    delete task;
}

/**
 * @brief ntpShow: the server, the last answer and offset, and the update
 *        period.
 */
std::string report()
{
    Lock l;
    const State& s = state();
    std::string o;
    if(s.server.empty())
        return "NTP: off (EPICS_TS_NTP_INET not set)\n";
    o += "NTP server   " + s.server + "\n";
    o += "updates      " + (s.osOwnsClock ? std::string("none: the operating system keeps this clock")
                                         : s.running ? "every " + std::to_string(s.periodS) + " s"
                                                     : std::string("off")) + "\n";
    o += "answers      " + std::to_string(s.successes) + ", failures " + std::to_string(s.failures) +
         (s.consecutiveFailures ? " (" + std::to_string(s.consecutiveFailures) + " in a row)" : std::string()) + "\n";
    if(s.haveLast)
    {
        char b[160];
        std::snprintf(b, sizeof b, "last answer  stratum %d, ref %s, delay %.2f ms, offset %+.3f ms\n",
                      s.last.stratum, s.last.reference.c_str(), s.last.delayMs, s.last.offsetMs);
        o += b;
    }
    if(s.lastSet)
        o += "clock set    " + formatUtc(s.lastSetAt) + "\n";
    if(s.consecutiveFailures && !s.lastError.empty())
        o += "last error   " + s.lastError + "\n";
    return o;
}

/* Shell commands: ntpShow, ntpSync [address[:port]]. */
#if PARAS_SHELL
/**
 * @brief Shell commands ntpShow (status) and ntpSync [address[:port]] (set the
 *        clock now).
 */
void registerCommands(shell::CommandRegistry& registry)
{
    shell::CommandInfo show;
    show.name = "ntpShow";
    show.usage = "ntpShow";
    show.description = "SNTP client status (EPICS_TS_NTP_INET)";
    show.handler = [](const std::vector<std::string>&, const shell::CommandContext& context) -> int
    {
        context.write(report());
        return 0;
    };
    registry.add(show);

    shell::CommandInfo sync;
    sync.name = "ntpSync";
    sync.usage = "ntpSync [address[:port]]";
    sync.description = "Ask an NTP server for the time now and set the clock (where the IOC owns it)";
    sync.handler = [](const std::vector<std::string>& args, const shell::CommandContext& context) -> int
    {
        std::string server;
        if(args.size() == 2)
            server = args[1];
        else if(const char* env = std::getenv("EPICS_TS_NTP_INET"))
            server = env;
        if(server.empty() || args.size() > 2)
        {
            context.write("Usage: ntpSync [address[:port]]  (default: $EPICS_TS_NTP_INET)\n");
            return 1;
        }
        SntpResult r;
        bool set = false;
        std::string error;
        const bool ok = syncOnce(server, 2000, r, set, error);
        bool configured;
        {
            Lock l;
            configured = server == state().server;
        }
        if(configured)
            record(ok, r, set, error);           // ntpShow is about the configured server
        if(!ok)
        {
            context.write("ntpSync: " + server + ": " + error + "\n");
            return 1;
        }
        char b[200];
        std::snprintf(b, sizeof b, "%s: %s, stratum %d (ref %s), delay %.2f ms", server.c_str(),
                      formatUtc(r.time).c_str(), r.stratum, r.reference.c_str(), r.delayMs);
        std::string line = b;
        if(r.hadLocalTime)
        {
            std::snprintf(b, sizeof b, ", offset %+.3f ms", r.offsetMs);
            line += b;
        }
        line += set ? ", clock set\n" : "; clock not set: the operating system keeps it\n";
        context.write(line);
        return 0;
    };
    registry.add(sync);
}
#else
void registerCommands(shell::CommandRegistry&) {}
#endif

} // namespace timesync
} // namespace paras
