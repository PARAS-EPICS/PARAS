// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file paras_danfysik_sim.cpp
 * @brief paras-danfysik-sim: a Danfysik System 8000 magnet power supply
 *        simulator for StreamDevice tests and demos (Linux host tool), speaking
 *        the ASCII protocol over TCP as a power supply behind a terminal server
 *        does.
 *
 *   paras-danfysik-sim [--port 4001] [--bind 127.0.0.1] [--slew 200000]
 *                      [--full-scale 100] [--quiet]
 *
 * Commands end with CR; replies end with LF CR. Values are ppm of full
 * scale (0..1000000), six digits, as the supply reports them.
 *
 *   AD 8        output current (ppm)        AD 2   output voltage (ppm)
 *   AD n        other ADC channels: 000000
 *   RA          current setpoint (ppm)      WA n   set the setpoint (no reply)
 *   N  / F      power on / off (no reply)   RS     reset interlocks (no reply)
 *   S1          status: 24 characters, '!' active, '.' not:
 *               0 main power OFF, 1 polarity reversed, 2 local mode,
 *               3 interlock (any), 4 over-temperature, 5 water flow,
 *               6 DC overcurrent, 22 output ramping, 23 sum interlock
 *   PO + / PO - polarity (no reply)         PO     "+" or "-"
 *   REM / LOC   remote / local              CMD    " REM" or " LOC" (leading space)
 *   ADR [n]     address (multidrop; any n accepted)
 *   VER         "PARAS-SIM DANFYSIK 8000 1.0"
 * Unknown commands, and writes in local mode: "?" (as the supply's error
 * reply).
 * The current ramps to the setpoint at --slew ppm/s while power is on; off
 * ramps to 0. Voltage follows the current (a 1 ohm load scaled to full scale).
 *
 * Test controls on standard input, one per line (answers on stdout):
 *   get                       current, setpoint, power, status string
 *   interlock N on|off        set status bit N (3..6, 23 trip the power)
 *   mute on|off               stop / resume answering
 *   garbage on|off            answer every query with "garbage"
 *   delay MS                  wait MS before each reply
 *   drop                      close every client connection
 *   unsolicited TEXT          send TEXT (plus LF CR) to every client
 *   stats                     counts of commands, replies, errors
 *   quit
 */
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

namespace {

/**
 * @brief The simulated power supply: current and setpoint (ppm of full scale),
 *        on/off, polarity, slew rate and status bits.
 */
struct Supply
{
    double current = 0;          ///< ppm
    long setpoint = 0;           ///< ppm
    bool on = false;
    bool reversed = false;
    bool local = false;
    bool status[24] = {};
    double slew = 200000;        ///< ppm per second
    std::string address = "0";
};

/** @brief Command-line settings: port, bind address, quiet. */
struct Options
{
    int port = 4001;
    std::string bind = "127.0.0.1";
    bool quiet = false;
};

Supply g_ps;
bool g_mute = false, g_garbage = false;
int g_delayMs = 0;
unsigned long g_commands = 0, g_replies = 0, g_errors = 0;

/** @brief Monotonic milliseconds. */
long long nowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

/**
 * @brief Move the current towards the setpoint (0 when off) by the slew rate
 *        over `seconds`.
 */
void advance(double seconds)
{
    const double target = g_ps.on ? static_cast<double>(g_ps.setpoint) : 0.0;
    const double step = g_ps.slew * seconds;
    if(std::fabs(target - g_ps.current) <= step)
        g_ps.current = target;
    else
        g_ps.current += target > g_ps.current ? step : -step;
}

/** @brief The 24 status bits as the supply reports them (S1 reply). */
std::string statusString()
{
    bool s[24];
    std::copy(g_ps.status, g_ps.status + 24, s);
    s[0] = !g_ps.on;
    s[1] = g_ps.reversed;
    s[2] = g_ps.local;
    s[3] = s[4] || s[5] || s[6] || s[23];
    s[22] = g_ps.on && std::fabs(g_ps.current - static_cast<double>(g_ps.setpoint)) > 0.5;
    std::string out;
    for(bool b : s)
        out += b ? '!' : '.';
    return out;
}

/** @brief `v` as six digits, clamped to 0..1000000. */
std::string six(long v)
{
    char b[16];
    std::snprintf(b, sizeof b, "%06ld", v < 0 ? 0 : v > 1000000 ? 1000000 : v);
    return b;
}

/** @brief The reply to one command (without terminator); empty: no reply. */
std::string answer(const std::string& line, bool& reply)
{
    reply = true;
    std::string cmd = line;
    while(!cmd.empty() && cmd.back() == ' ')
        cmd.pop_back();
    ++g_commands;
    if(g_garbage)
        return "garbage";
    auto arg = [&](std::size_t n) { return cmd.size() > n ? cmd.substr(n) : std::string(); };
    if(cmd.compare(0, 3, "AD ") == 0)
    {
        const int ch = std::atoi(arg(3).c_str());
        if(ch == 8)
            return six(std::lround(g_ps.current));
        if(ch == 2)
            return six(std::lround(g_ps.current * 0.9));
        return "000000";
    }
    if(cmd == "RA")
        return six(g_ps.setpoint);
    if(cmd == "S1")
        return statusString();
    if(cmd == "VER")
        return "PARAS-SIM DANFYSIK 8000 1.0";
    if(cmd == "PO")
        return g_ps.reversed ? "-" : "+";
    if(cmd == "CMD")
        return g_ps.local ? " LOC" : " REM";   // leading space, as the real supply
    if(cmd == "ADR")
        return g_ps.address;
    /* Commands without a reply; refused in local mode. */
    const bool write = cmd.compare(0, 3, "WA ") == 0 || cmd == "N" || cmd == "F" || cmd == "RS" ||
                       cmd == "PO +" || cmd == "PO -";
    if(write && g_ps.local)
    {
        ++g_errors;
        return "?";
    }
    reply = false;
    if(cmd.compare(0, 3, "WA ") == 0)
    {
        char* end = 0;
        const long v = std::strtol(arg(3).c_str(), &end, 10);
        if(*end != '\0' || v < 0 || v > 1000000)
        {
            ++g_errors;
            reply = true;
            return "?";
        }
        g_ps.setpoint = v;
        return std::string();
    }
    if(cmd == "N")
    {
        if(!(g_ps.status[4] || g_ps.status[5] || g_ps.status[6] || g_ps.status[23]))
            g_ps.on = true;
        return std::string();
    }
    if(cmd == "F")
    {
        g_ps.on = false;
        return std::string();
    }
    if(cmd == "RS")
    {
        for(int b : { 4, 5, 6, 23 })
            g_ps.status[b] = false;
        return std::string();
    }
    if(cmd == "PO +" || cmd == "PO -")
    {
        g_ps.reversed = cmd == "PO -";
        return std::string();
    }
    if(cmd == "REM" || cmd == "LOC")
    {
        g_ps.local = cmd == "LOC";
        return std::string();
    }
    if(cmd.compare(0, 4, "ADR ") == 0)
    {
        g_ps.address = arg(4);
        return std::string();
    }
    reply = true;
    ++g_errors;
    return "?";
}

/**
 * @brief A command on the simulator's standard input: get, interlock (a trip
 *        switches the supply off), mute, drop, stats, quit.
 */
void control(const std::string& line, std::vector<int>& clients)
{
    char what[64] = {}, onoff[16] = {};
    int n = 0;
    if(line == "get")
    {
        std::printf("current %ld setpoint %ld power %s status %s\n", std::lround(g_ps.current), g_ps.setpoint,
                    g_ps.on ? "on" : "off", statusString().c_str());
    }
    else if(std::sscanf(line.c_str(), "interlock %d %15s", &n, onoff) == 2 && n >= 0 && n < 24)
    {
        g_ps.status[n] = std::strcmp(onoff, "on") == 0;
        if(g_ps.status[n] && (n == 4 || n == 5 || n == 6 || n == 23))
            g_ps.on = false;   // a trip switches the supply off
        std::printf("ok\n");
    }
    else if(std::sscanf(line.c_str(), "mute %15s", onoff) == 1)
        g_mute = std::strcmp(onoff, "on") == 0, std::printf("ok\n");
    else if(std::sscanf(line.c_str(), "garbage %15s", onoff) == 1)
        g_garbage = std::strcmp(onoff, "on") == 0, std::printf("ok\n");
    else if(std::sscanf(line.c_str(), "delay %d", &n) == 1)
        g_delayMs = std::max(0, n), std::printf("ok\n");
    else if(line == "drop")
    {
        for(int fd : clients)
            ::close(fd);
        clients.clear();
        std::printf("ok\n");
    }
    else if(line.compare(0, 12, "unsolicited ") == 0)
    {
        const std::string msg = line.substr(12) + "\n\r";
        for(int fd : clients)
            (void)!::write(fd, msg.data(), msg.size());
        std::printf("ok\n");
    }
    else if(line == "stats")
        std::printf("commands %lu replies %lu errors %lu clients %zu\n", g_commands, g_replies, g_errors, clients.size());
    else if(line == "quit")
        std::exit(0);
    else if(std::sscanf(line.c_str(), "%63s", what) == 1)
        std::printf("unknown control '%s'\n", what);
    std::fflush(stdout);
}

} // namespace

/**
 * @brief SIGTERM or SIGINT ends the simulator normally (so a coverage build
 *        writes its counts).
 */
static volatile sig_atomic_t g_stop = 0;
/** @brief SIGINT/SIGTERM: stop the main loop. */
static void onStop(int) { g_stop = 1; }

int main(int argc, char** argv)
{
    Options o;
    for(int i = 1; i < argc; ++i)
    {
        const std::string a = argv[i];
        if(a == "--port" && i + 1 < argc)
            o.port = std::atoi(argv[++i]);
        else if(a == "--bind" && i + 1 < argc)
            o.bind = argv[++i];
        else if(a == "--slew" && i + 1 < argc)
            g_ps.slew = std::atof(argv[++i]);
        else if(a == "--quiet")
            o.quiet = true;
        else
        {
            std::fprintf(stderr, "usage: %s [--port 4001] [--bind 127.0.0.1] [--slew ppm/s] [--quiet]\n", argv[0]);
            return a == "-h" || a == "--help" ? 0 : 2;
        }
    }
    signal(SIGPIPE, SIG_IGN);
    signal(SIGTERM, onStop);
    signal(SIGINT, onStop);
    const int ls = ::socket(AF_INET, SOCK_STREAM, 0);
    int one = 1;
    ::setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    sockaddr_in addr = sockaddr_in();
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<uint16_t>(o.port));
    if(::inet_pton(AF_INET, o.bind.c_str(), &addr.sin_addr) != 1 ||
       ::bind(ls, reinterpret_cast<sockaddr*>(&addr), sizeof addr) != 0 || ::listen(ls, 8) != 0)
    {
        std::fprintf(stderr, "cannot listen on %s:%d: %s\n", o.bind.c_str(), o.port, std::strerror(errno));
        return 1;
    }
    if(!o.quiet)
        std::printf("Danfysik 8000 simulator on %s:%d (slew %.0f ppm/s)\n", o.bind.c_str(), o.port, g_ps.slew);
    std::fflush(stdout);
    std::vector<int> clients;
    std::vector<std::string> buffers;
    std::string stdinLine;
    long long last = nowMs();
    while(!g_stop)
    {
        std::vector<pollfd> fds;
        fds.push_back({ ls, POLLIN, 0 });
        fds.push_back({ 0, POLLIN, 0 });
        for(int c : clients)
            fds.push_back({ c, POLLIN, 0 });
        ::poll(fds.data(), fds.size(), 50);
        const long long now = nowMs();
        advance((now - last) / 1000.0);
        last = now;
        if(fds[0].revents & POLLIN)
        {
            const int c = ::accept(ls, 0, 0);
            if(c >= 0)
            {
                ::setsockopt(c, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
                clients.push_back(c);
                buffers.push_back(std::string());
            }
        }
        if(fds[1].revents & (POLLIN | POLLHUP))
        {
            char ch;
            const ssize_t n = ::read(0, &ch, 1);
            if(n <= 0)
                fds[1].fd = -1;   // stdin closed: keep serving
            else if(ch == '\n')
            {
                control(stdinLine, clients);
                stdinLine.clear();
                buffers.resize(clients.size());
            }
            else
                stdinLine += ch;
        }
        for(std::size_t k = 0; k < clients.size(); ++k)
        {
            if(k + 2 >= fds.size() || !(fds[k + 2].revents & (POLLIN | POLLHUP | POLLERR)))
                continue;
            char buf[256];
            const ssize_t n = ::read(clients[k], buf, sizeof buf);
            if(n <= 0)
            {
                ::close(clients[k]);
                clients.erase(clients.begin() + static_cast<long>(k));
                buffers.erase(buffers.begin() + static_cast<long>(k));
                break;
            }
            buffers[k].append(buf, static_cast<std::size_t>(n));
            std::size_t cr;
            while((cr = buffers[k].find('\r')) != std::string::npos)
            {
                std::string line = buffers[k].substr(0, cr);
                buffers[k].erase(0, cr + 1);
                if(!line.empty() && line[0] == '\n')
                    line.erase(0, 1);
                bool reply;
                const std::string a = answer(line, reply);
                if(!reply || g_mute)
                    continue;
                if(g_delayMs > 0)
                    ::usleep(static_cast<useconds_t>(g_delayMs) * 1000);
                const std::string out = a + "\n\r";
                (void)!::write(clients[k], out.data(), out.size());
                ++g_replies;
            }
        }
    }
    for(int c : clients)
        ::close(c);
    ::close(ls);
    return 0;
}
