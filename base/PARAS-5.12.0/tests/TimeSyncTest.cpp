// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file TimeSyncTest.cpp
 * @brief Regression test of the SNTP client (Framework/ParasTimeSync.cpp)
 *        against a fake NTP server in this process.
 *
 * Covers: a normal answer, the server's clock ahead, kiss-o'-death, an
 * unsynchronised server (leap 3, stratum 16), a forged reply (wrong origin), a
 * non-server reply, an old version, a reply with no transmit time, a short
 * datagram, a silent server, address and port errors, NTP era 1 (after 2036),
 * formatUtc, startFromEnvironment (off, success, failure and recovery through
 * the update task), and the shell commands ntpShow and ntpSync.
 *
 * On Linux the operating system owns the clock: the client queries and never
 * sets it, which the test checks too.
 */
#include "ParasTimeSync.h"
#include "Shell/CommandRegistry.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace {

/** @brief How the fake NTP server answers. */
enum Mode
{
    M_OK, M_AHEAD, M_KISS, M_LEAP3, M_STRATUM16, M_FORGED, M_CLIENTMODE, M_OLDVERSION, M_NOXMIT, M_SHORT,
    M_SILENT, M_ERA1
};

std::atomic<int> g_mode(M_OK);
std::atomic<bool> g_run(true);
std::atomic<int> g_requests(0);
int g_fd = -1;
uint16_t g_port = 0;
int g_failures = 0;
int g_checks = 0;

const uint32_t kNtpToUnix = 2208988800u;

/** @brief Store 32 bits big-endian. */
void put32(uint8_t* p, uint32_t v)
{
    p[0] = static_cast<uint8_t>(v >> 24);
    p[1] = static_cast<uint8_t>(v >> 16);
    p[2] = static_cast<uint8_t>(v >> 8);
    p[3] = static_cast<uint8_t>(v);
}

/** @brief Store an NTP timestamp for POSIX seconds. */
void putTime(uint8_t* p, double unixSeconds)
{
    const double s = std::floor(unixSeconds);
    const uint32_t frac = static_cast<uint32_t>((unixSeconds - s) * 4294967296.0);
    put32(p, static_cast<uint32_t>(static_cast<uint64_t>(s) + kNtpToUnix));
    put32(p + 4, frac);
}

/** @brief The current time in POSIX seconds. */
double now()
{
    timeval tv;
    gettimeofday(&tv, 0);
    return tv.tv_sec + tv.tv_usec / 1e6;
}

/** @brief The fake NTP server's thread. */
void server()
{
    uint8_t in[512];
    while(g_run)
    {
        sockaddr_in from{};
        socklen_t len = sizeof from;
        const ssize_t n = recvfrom(g_fd, in, sizeof in, 0, reinterpret_cast<sockaddr*>(&from), &len);
        if(n < 48)
            continue;
        ++g_requests;
        const int mode = g_mode;
        if(mode == M_SILENT)
            continue;
        const double t2 = now();
        uint8_t out[48];
        std::memset(out, 0, sizeof out);
        int leap = 0, version = 4, pmode = 4, stratum = 2;
        if(mode == M_LEAP3)
            leap = 3;
        if(mode == M_STRATUM16)
            stratum = 16;
        if(mode == M_KISS)
            stratum = 0;
        if(mode == M_CLIENTMODE)
            pmode = 3;
        if(mode == M_OLDVERSION)
            version = 2;
        out[0] = static_cast<uint8_t>((leap << 6) | (version << 3) | pmode);
        out[1] = static_cast<uint8_t>(stratum);
        if(mode == M_KISS)
            std::memcpy(out + 12, "RATE", 4);
        else
        {
            const uint8_t ref[4] = { 192, 168, 1, 1 };
            std::memcpy(out + 12, ref, 4);
        }
        // origin = the client's transmit timestamp (the nonce)
        std::memcpy(out + 24, in + 40, 8);
        if(mode == M_FORGED)
            std::memset(out + 24, 0x11, 8);
        const double offset = mode == M_AHEAD ? 5.0 : 0.0;
        if(mode == M_ERA1)
        {
            // 2040-01-01 00:00:00 UTC: its NTP seconds have wrapped past 2^32 (era 1)
            putTime(out + 32, 2208988800.0);
            putTime(out + 40, 2208988800.0 + 0.0002);
        }
        else
        {
            putTime(out + 32, t2 + offset);
            if(mode != M_NOXMIT)
                putTime(out + 40, now() + offset);
        }
        const size_t size = mode == M_SHORT ? 20 : sizeof out;
        sendto(g_fd, out, size, 0, reinterpret_cast<sockaddr*>(&from), len);
    }
}

void check(bool ok, const std::string& what, const std::string& detail = std::string())
{
    ++g_checks;
    if(!ok)
    {
        ++g_failures;
        std::printf("FAIL %s %s\n", what.c_str(), detail.c_str());
    }
}

/** @brief "127.0.0.1:port" of the fake server. */
std::string addr()
{
    return "127.0.0.1:" + std::to_string(g_port);
}

bool query(int mode, paras::timesync::SntpResult& r, std::string& error, int timeoutMs = 500)
{
    g_mode = mode;
    error.clear();
    return paras::timesync::sntpQuery(addr(), timeoutMs, r, error);
}

/** @brief Run the command `args` and return what it printed. */
std::string run(paras::shell::CommandRegistry& reg, const std::vector<std::string>& args, int& status)
{
    std::string out;
    paras::shell::CommandContext ctx;
    ctx.write = [&out](const std::string& s) { out += s; };
    const paras::shell::CommandInfo* c = reg.find(args.at(0));
    if(c == 0)
        return "<no command>";
    status = c->handler(args, ctx);
    return out;
}

} // namespace

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    using namespace paras::timesync;

    // fake server on an ephemeral port
    g_fd = socket(AF_INET, SOCK_DGRAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    bind(g_fd, reinterpret_cast<sockaddr*>(&a), sizeof a);
    socklen_t al = sizeof a;
    getsockname(g_fd, reinterpret_cast<sockaddr*>(&a), &al);
    g_port = ntohs(a.sin_port);
    timeval tv{ 0, 100000 };
    setsockopt(g_fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    std::thread srv(server);

    // ---- formatUtc ----
    check(formatUtc(pva::osal::TimeStamp(0, 0)) == "1970-01-01 00:00:00.000000 UTC", "formatUtc epoch",
          formatUtc(pva::osal::TimeStamp(0, 0)));
    check(formatUtc(pva::osal::TimeStamp(1797395989, 0)) == "2026-12-16 04:39:49.000000 UTC", "formatUtc 2026",
          formatUtc(pva::osal::TimeStamp(1797395989, 0)));
    check(formatUtc(pva::osal::TimeStamp(951782400, 123456000)) == "2000-02-29 00:00:00.123456 UTC",
          "formatUtc leap day", formatUtc(pva::osal::TimeStamp(951782400, 123456000)));
    check(formatUtc(pva::osal::TimeStamp(-1, 0)) == "1969-12-31 23:59:59.000000 UTC", "formatUtc before 1970",
          formatUtc(pva::osal::TimeStamp(-1, 0)));

    // ---- report before any start ----
    check(report().find("off") != std::string::npos, "report: off when unset", report());

    // ---- address errors ----
    SntpResult r;
    std::string e;
    check(!sntpQuery("ntp.example.org", 200, r, e) && e.find("numeric") != std::string::npos, "hostname refused", e);
    check(!sntpQuery("1.2.3.4:99999", 200, r, e) && e.find("port") != std::string::npos, "port range", e);
    check(!sntpQuery("1.2.3.4:", 200, r, e) && e.find("port") != std::string::npos, "empty port", e);
    check(!sntpQuery("1.2.3.4:12x", 200, r, e) && e.find("port") != std::string::npos, "port text", e);
    check(!sntpQuery("300.1.1.1", 200, r, e) && e.find("numeric") != std::string::npos, "octet range", e);
    check(!sntpQuery("1.2.3.4.5", 200, r, e), "five octets", e);

    // ---- replies ----
    bool ok = query(M_OK, r, e);
    check(ok, "normal answer", e);
    check(r.stratum == 2 && r.reference == "192.168.1.1", "stratum and reference",
          std::to_string(r.stratum) + " " + r.reference);
    check(r.hadLocalTime && std::fabs(r.offsetMs) < 100.0, "offset near 0 on a synced host",
          std::to_string(r.offsetMs));
    check(r.delayMs >= 0 && r.delayMs < 100.0, "delay small", std::to_string(r.delayMs));

    ok = query(M_AHEAD, r, e);
    check(ok && std::fabs(r.offsetMs - 5000.0) < 100.0, "server 5 s ahead", std::to_string(r.offsetMs));

    ok = query(M_KISS, r, e);
    check(!ok && e.find("kiss-o'-death RATE") != std::string::npos, "kiss-o'-death", e);
    ok = query(M_LEAP3, r, e);
    check(!ok && e.find("not synchronised") != std::string::npos, "leap 3", e);
    ok = query(M_STRATUM16, r, e);
    check(!ok && e.find("not synchronised") != std::string::npos, "stratum 16", e);
    ok = query(M_CLIENTMODE, r, e);
    check(!ok && e.find("not an NTP server reply") != std::string::npos, "client-mode reply", e);
    ok = query(M_OLDVERSION, r, e);
    check(!ok && e.find("not an NTP server reply") != std::string::npos, "version 2", e);
    ok = query(M_NOXMIT, r, e);
    check(!ok && e.find("no transmit time") != std::string::npos, "no transmit time", e);
    ok = query(M_FORGED, r, e, 300);
    check(!ok && e.find("no answer") != std::string::npos, "forged origin ignored", e);
    ok = query(M_SHORT, r, e, 300);
    check(!ok && e.find("no answer") != std::string::npos, "short datagram ignored", e);
    ok = query(M_SILENT, r, e, 300);
    check(!ok && e.find("no answer") != std::string::npos, "silent server", e);

    // era 1: a server time in 2040 (NTP seconds wrapped past 2^32)
    ok = query(M_ERA1, r, e);
    check(ok && formatUtc(r.time).compare(0, 10, "2040-01-01") == 0, "NTP era 1 (2040)",
          ok ? formatUtc(r.time) : e);

    // ---- syncOnce on Linux: queried, never set ----
    bool set = true;
    g_mode = M_OK;
    ok = syncOnce(addr(), 500, r, set, e);
    check(ok && !set, "syncOnce on Linux does not set the clock", e);

    // ---- shell commands ----
    paras::shell::CommandRegistry reg;
    registerCommands(reg);
    int status = -1;
    std::string out = run(reg, { "ntpShow" }, status);
    check(status == 0 && out.find("off") != std::string::npos, "ntpShow off", out);
    unsetenv("EPICS_TS_NTP_INET");
    out = run(reg, { "ntpSync" }, status);
    check(status == 1 && out.find("Usage") != std::string::npos, "ntpSync without a server", out);
    out = run(reg, { "ntpSync", "a", "b" }, status);
    check(status == 1 && out.find("Usage") != std::string::npos, "ntpSync too many arguments", out);
    g_mode = M_OK;
    out = run(reg, { "ntpSync", addr() }, status);
    check(status == 0 && out.find("offset") != std::string::npos &&
              out.find("operating system keeps it") != std::string::npos,
          "ntpSync explicit server", out);
    g_mode = M_KISS;
    out = run(reg, { "ntpSync", addr() }, status);
    check(status == 1 && out.find("kiss") != std::string::npos, "ntpSync error", out);

    // ---- startFromEnvironment: unset does nothing ----
    startFromEnvironment();
    check(report().find("off") != std::string::npos, "unset: still off", report());

    // ---- success on Linux: the OS keeps the clock, no task ----
    g_mode = M_OK;
    setenv("EPICS_TS_NTP_INET", addr().c_str(), 1);
    setenv("PARAS_NTP_WAIT", "2", 1);
    setenv("PARAS_NTP_PERIOD", "notanumber", 1);
    startFromEnvironment();
    out = report();
    check(out.find("operating system keeps this clock") != std::string::npos, "OS keeps the clock", out);
    check(out.find("last answer") != std::string::npos, "last answer shown", out);
    out = run(reg, { "ntpShow" }, status);
    check(status == 0 && out.find(addr()) != std::string::npos, "ntpShow names the server", out);
    out = run(reg, { "ntpSync" }, status);
    check(status == 0 && out.find("stratum 2") != std::string::npos, "ntpSync from the environment", out);

    // ---- a refused setting ends the wait at once ----
    setenv("EPICS_TS_NTP_INET", "not-an-address", 1);
    setenv("PARAS_NTP_PERIOD", "0", 1);
    const auto t0 = std::chrono::steady_clock::now();
    startFromEnvironment();
    const double waited = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    check(waited < 1.0, "bad address: no waiting", std::to_string(waited));

    // ---- failure, then recovery through the update task ----
    g_mode = M_SILENT;
    setenv("EPICS_TS_NTP_INET", addr().c_str(), 1);
    setenv("PARAS_NTP_WAIT", "1", 1);
    setenv("PARAS_NTP_PERIOD", "1", 1);
    startFromEnvironment();                         // fails, starts the task (1 s)
    out = report();
    check(out.find("every 1 s") != std::string::npos, "update task running", out);
    check(out.find("last error") != std::string::npos, "last error shown", out);
    std::this_thread::sleep_for(std::chrono::milliseconds(2600));   // one more failure in the task
    g_mode = M_OK;                                  // the server comes back
    std::this_thread::sleep_for(std::chrono::milliseconds(2600));
    out = report();
    check(out.find("operating system keeps this clock") != std::string::npos, "task: recovered, then stops", out);

    // ---- out-of-range settings fall back to the defaults ----
    setenv("PARAS_NTP_WAIT", "-5", 1);
    setenv("PARAS_NTP_PERIOD", "999999", 1);
    setenv("EPICS_TS_NTP_INET", addr().c_str(), 1);
    startFromEnvironment();
    check(report().find("operating system keeps this clock") != std::string::npos, "defaults after bad values",
          report());

    g_run = false;
    srv.join();
    close(g_fd);
    std::printf("TimeSyncTest: %s (%d checks, %d requests to the fake server)\n", g_failures ? "FAIL" : "PASS",
                g_checks, static_cast<int>(g_requests));
    return g_failures ? 1 : 0;
}
