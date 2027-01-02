// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file paras_device_sim.cpp
 * @brief paras-device-sim: simulators for the site's StreamDevice instruments,
 *        one TCP port per device, as each device sits behind a terminal server
 *        port.
 *
 * Linux host tool for PARAS StreamDevice tests and demos.
 *
 *   paras-device-sim --dev MODEL:PORT [--dev MODEL:PORT ...]
 *                    [--bind 127.0.0.1] [--slew 10] [--quiet]
 *
 * Models and the protocol files they answer:
 *
 *   sys9100   Danfysik SYS-9100 power supply        SYS9100.proto
 *   psc232    Delta PSC232 steerer power supply     steerer.proto
 *   fc        Faraday cup controller                fc.proto
 *   bpm       BPM channel/gain selector             beam.proto
 *
 * Several --dev of the same model give independent devices, e.g. an X and
 * a Y steerer:   --dev sys9100:4011 --dev sys9100:4012
 *
 * ---- sys9100 (SYS9100.proto) ------------------------------------------------
 * Commands end with LF CR (the proto's last "Terminator = LF CR" sets both
 * directions); CR alone or LF alone is accepted too. Replies end with LF CR.
 *   S1H            status word, 6 hex digits (bits as sys9100.db stat_trf):
 *                  0x800000 power OFF, 0x004000 sum interlock,
 *                  0x002000 DC overcurrent, 0x001000 DC overload,
 *                  0x000200 phase, 0x000100 MPS water, 0x000080 earth,
 *                  0x000040 thermal, 0x000020 MPS temp, 0x000010 door,
 *                  0x000008 magnet water, 0x000004 magnet temp,
 *                  0x000002 NOT ready
 *   AD 0           output current, 10 mA units (sys9100.db I_RD = A/100)
 *   AD 2           output voltage, 10 mV units;  other AD n: 0
 *   DA 0           setpoint, reply "0 \<value>" in mA (I_RSET = raw/1000)
 *   DA 0 \<n>       set setpoint, mA (no reply); clamped to full scale
 *   N / F          power on / off (no reply);  RS  reset interlocks
 *   CMDSTATE       "REMOTE" or "LOCAL";  REM / LOC  set it (no reply)
 *   In LOCAL, DA/N/F/RS are ignored, as the supply does with remote writes.
 * Current ramps to the setpoint at --slew A/s while on, to 0 when off.
 * Full scale 100 A (sys9100.db I_CSET DRVH); load 0.1 ohm.
 *
 * ---- psc232 (steerer.proto) -------------------------------------------------
 * Commands end with CR LF; replies end with LF CR EOT.
 *   *IDN?  CH 1  CH?  REM  REM?  SO:VO \<f>  SO:VO:MA \<f>  SO:CU \<f>
 *   SO:CU:MA \<f>  SO:CU?  SO:FU:RSD 0|1 (0 = enabled)  SO:FU:RSD?
 *   SO:FU:OUTA|OUTB 0|1  ME:VO?  ME:CU?  SE:DI:DA?
 * 30 V / 10 A supply into a 1 ohm load; output follows the set current when
 * enabled (RSD 0), within the voltage limit.
 *
 * ---- fc (fc.proto) and bpm (beam.proto)
 * --------------------------------------
 * Terminator ':' both ways.
 *   fc   \@A\<a>F\<f>G1C<0|1>   move cup f of channel a out (0) / in (1), no reply
 *        \@A\<a>F1G1S1         status: @ a  s  1  0000  nnnnn
 *                            a = channel, s = 1 if any cup of the channel is
 *                            in, 1 = gain, nnnnn = beam counts (0 when all out)
 *   bpm  \@A\<a>C\<c>B\<b>G\<g>S\<s>   select (no reply); shown by 'get'
 *
 * Test controls on standard input, one per line ('PORT' = a --dev port):
 *   get                          state of every device
 *   PORT interlock NAME on|off   sys9100: door, mpswater, magwater, mpstemp,
 *                                magtemp, thermal, earth, phase, overcurrent,
 *                                overload (any one trips the power)
 *   PORT mute on|off             stop / resume answering
 *   PORT delay MS                wait MS before each reply
 *   PORT local on|off            sys9100: local mode
 *   PORT beam N                  fc: beam counts while a cup is in
 *   PORT unsolicited TEXT        send TEXT + terminator to that port's clients
 *   drop                         close every client connection
 *   stats                        per device: commands, replies, errors
 *   log on|off                   print every command received (with time)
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
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace {

/** @brief Monotonic milliseconds. */
long long nowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

bool g_log = false;
long long g_start = nowMs();

/* ---- Common device frame -------------------------------------------------- */

/**
 * @brief One simulated device: its model, TCP port, listening socket and
 *        clients; each model answers its own commands.
 */
struct Device
{
    std::string model;
    int port = 0;
    int listenFd = -1;
    std::vector<int> clients;
    std::vector<std::string> buffers;
    bool mute = false;
    int delayMs = 0;
    unsigned long commands = 0, replies = 0, errors = 0;

    /** @brief Models are deleted at exit. */
    virtual ~Device() {}
    /**
     * @brief Split the input into commands; true: one complete command in
     *        'line'.
     */
    virtual bool nextCommand(std::string& buffer, std::string& line) = 0;
    /** @brief Reply to one command (no terminator); reply=false: none. */
    virtual std::string answer(const std::string& cmd, bool& reply) = 0;
    virtual std::string replyTerminator() const = 0;
    /** @brief Let time pass (ramps); default nothing. */
    virtual void advance(double seconds) { (void)seconds; }
    virtual std::string state() const = 0;
    virtual bool control(const std::string& what, const std::string& rest) { (void)what; (void)rest; return false; }
};

/** @brief Commands ended by CR and/or LF: any run of CR/LF ends a command. */
bool splitLines(std::string& buffer, std::string& line)
{
    for(;;)
    {
        const std::size_t end = buffer.find_first_of("\r\n");
        if(end == std::string::npos)
            return false;
        line = buffer.substr(0, end);
        buffer.erase(0, end + 1);
        while(!line.empty() && line.back() == ' ')
            line.pop_back();
        if(!line.empty())
            return true;    // skip the empty piece between CR and LF
    }
}

/** @brief True for on, 1 or yes. */
bool onOff(const std::string& s) { return s == "on" || s == "1" || s == "yes"; }

/* ---- Danfysik SYS-9100 -------------------------------------------------------- */

/**
 * @brief Danfysik SYS-9100 power supply (SYS9100.proto): current ramping to the
 *        setpoint, power, remote/local and fault bits.
 */
struct Sys9100 : Device
{
    double current = 0;          ///< A
    double setpoint = 0;         ///< A
    double slew = 10;            ///< A/s
    double fullScale = 100;      ///< A
    double load = 0.1;           ///< ohm
    bool on = false;
    bool local = false;
    unsigned long faults = 0;    ///< fault bits of the status word

    /** @brief The fault names of --fault and their status bits. */
    static const std::map<std::string, unsigned long>& faultBits()
    {
        static const std::map<std::string, unsigned long> m = {
            { "overcurrent", 0x002000 }, { "overload", 0x001000 }, { "phase", 0x000200 },
            { "mpswater", 0x000100 },    { "earth", 0x000080 },    { "thermal", 0x000040 },
            { "mpstemp", 0x000020 },     { "door", 0x000010 },     { "magwater", 0x000008 },
            { "magtemp", 0x000004 } };
        return m;
    }

    /**
     * @brief The 24-bit status word (power off, interlock, not ready, faults).
     */
    unsigned long statusWord() const
    {
        unsigned long w = faults;
        if(!on) w |= 0x800000;
        if(faults) w |= 0x004000;            // summary interlock
        if(faults) w |= 0x000002;            // not ready while interlocked
        return w;
    }

    bool nextCommand(std::string& b, std::string& l) override { return splitLines(b, l); }
    /** @brief Replies end with LF CR. */
    std::string replyTerminator() const override { return "\n\r"; }

    /** @brief Ramp the current towards the setpoint (0 when off). */
    void advance(double s) override
    {
        const double target = on ? setpoint : 0.0;
        const double step = slew * s;
        if(std::fabs(target - current) <= step) current = target;
        else current += target > current ? step : -step;
    }

    std::string answer(const std::string& cmd, bool& reply) override
    {
        reply = true;
        char b[64];
        if(cmd == "S1H")
        {
            std::snprintf(b, sizeof b, "%06lX", statusWord());
            return b;
        }
        if(cmd == "CMDSTATE")
            return local ? "LOCAL" : "REMOTE";
        int ch = 0;
        long v = 0;
        char extra = 0;
        if(std::sscanf(cmd.c_str(), "AD %d%c", &ch, &extra) == 1)
        {
            if(ch == 0) std::snprintf(b, sizeof b, "%ld", std::lround(current * 100));
            else if(ch == 2) std::snprintf(b, sizeof b, "%ld", std::lround(current * load * 100));
            else std::snprintf(b, sizeof b, "0");
            return b;
        }
        if(std::sscanf(cmd.c_str(), "DA %d %ld%c", &ch, &v, &extra) == 2)
        {
            reply = false;
            if(local) { ++errors; return std::string(); }
            if(ch == 0)
                setpoint = std::min(std::max(v, 0L), std::lround(fullScale * 1000)) / 1000.0;
            return std::string();
        }
        if(std::sscanf(cmd.c_str(), "DA %d%c", &ch, &extra) == 1)
        {
            std::snprintf(b, sizeof b, "%d %ld", ch, ch == 0 ? std::lround(setpoint * 1000) : 0L);
            return b;
        }
        reply = false;
        if(cmd == "REM" || cmd == "LOC") { local = cmd == "LOC"; return std::string(); }
        if(cmd == "N" || cmd == "F" || cmd == "RS")
        {
            if(local) { ++errors; return std::string(); }
            if(cmd == "N") { if(!faults) on = true; }
            else if(cmd == "F") on = false;
            else faults = 0;
            return std::string();
        }
        ++errors;          // the supply ignores what it does not know
        return std::string();
    }

    /** @brief One status line for the console. */
    std::string state() const override
    {
        char b[200];
        std::snprintf(b, sizeof b, "current %.3f A  setpoint %.3f A  power %s  %s  status %06lX",
                      current, setpoint, on ? "on" : "off", local ? "LOCAL" : "REMOTE", statusWord());
        return b;
    }

    bool control(const std::string& what, const std::string& rest) override
    {
        std::istringstream in(rest);
        std::string a, b;
        in >> a >> b;
        if(what == "interlock" && faultBits().count(a))
        {
            if(onOff(b)) { faults |= faultBits().at(a); on = false; }
            else faults &= ~faultBits().at(a);
            return true;
        }
        if(what == "local") { local = onOff(a); return true; }
        return false;
    }
};

/* ---- Delta PSC232 steerer ---------------------------------------------------- */

/**
 * @brief Delta PSC232 steerer supply (steerer.proto): current and voltage
 *        setpoints into a resistive load, remote and shutdown.
 */
struct Psc232 : Device
{
    double setI = 0, setV = 0, maxI = 10, maxV = 30;
    double load = 1.0;                 ///< ohm
    bool remote = false;
    int rsd = 1;                       ///< 1 = shut down (power-up state), 0 = enabled
    int outA = 0, outB = 0;
    int channel = 1;

    bool nextCommand(std::string& b, std::string& l) override { return splitLines(b, l); }
    /** @brief Replies end with LF CR EOT. */
    std::string replyTerminator() const override { return "\n\r\x04"; }

    /**
     * @brief The output current: the set current, limited by the set voltage
     *        over the load (0 when shut down).
     */
    double outCurrent() const
    {
        if(rsd != 0) return 0;
        const double i = std::min(setI, maxI);
        return std::min(i, std::min(setV, maxV) / load);
    }

    std::string answer(const std::string& raw, bool& reply) override
    {
        std::string cmd = raw;
        for(char& c : cmd) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        reply = true;
        char b[96];
        double f = 0;
        int n = 0;
        if(cmd == "*IDN?") return "DELTA ELEKTRONIKA BV, PSC232 SIMULATOR (PARAS), S/N SIM0001";
        if(cmd == "CH?") { std::snprintf(b, sizeof b, "%d", channel); return b; }
        if(cmd == "REM?") return remote ? "1" : "0";
        if(cmd == "SO:CU?") { std::snprintf(b, sizeof b, "%.4f", setI); return b; }
        if(cmd == "SO:VO?") { std::snprintf(b, sizeof b, "%.4f", setV); return b; }
        if(cmd == "SO:FU:RSD?") { std::snprintf(b, sizeof b, "%d", rsd); return b; }
        if(cmd == "ME:CU?") { std::snprintf(b, sizeof b, "%.4f", outCurrent()); return b; }
        if(cmd == "ME:VO?") { std::snprintf(b, sizeof b, "%.4f", outCurrent() * load); return b; }
        if(cmd == "SE:DI:DA?") { std::snprintf(b, sizeof b, "%d", outA | (outB << 1)); return b; }
        reply = false;
        if(std::sscanf(cmd.c_str(), "CH %d", &n) == 1) { channel = n; return std::string(); }
        if(cmd == "REM") { remote = true; return std::string(); }
        if(std::sscanf(cmd.c_str(), "SO:VO:MA %lf", &f) == 1) { maxV = std::max(0.0, f); return std::string(); }
        if(std::sscanf(cmd.c_str(), "SO:CU:MA %lf", &f) == 1) { maxI = std::max(0.0, f); return std::string(); }
        if(std::sscanf(cmd.c_str(), "SO:VO %lf", &f) == 1) { setV = std::min(std::max(0.0, f), maxV); return std::string(); }
        if(std::sscanf(cmd.c_str(), "SO:CU %lf", &f) == 1) { setI = std::min(std::max(0.0, f), maxI); return std::string(); }
        if(std::sscanf(cmd.c_str(), "SO:FU:RSD %d", &n) == 1) { rsd = n ? 1 : 0; return std::string(); }
        if(std::sscanf(cmd.c_str(), "SO:FU:OUTA %d", &n) == 1) { outA = n ? 1 : 0; return std::string(); }
        if(std::sscanf(cmd.c_str(), "SO:FU:OUTB %d", &n) == 1) { outB = n ? 1 : 0; return std::string(); }
        ++errors;
        return std::string();
    }

    /** @brief One status line for the console. */
    std::string state() const override
    {
        char b[200];
        std::snprintf(b, sizeof b, "set %.4f A / %.2f V  out %.4f A  %s  %s  limits %.1f A %.1f V",
                      setI, setV, outCurrent(), rsd ? "SHUTDOWN" : "enabled", remote ? "REMOTE" : "local", maxI, maxV);
        return b;
    }
};

/* ---- ':'-terminated controllers (fc.proto, beam.proto) ---------------------- */

/**
 * @brief Take the next ':'-terminated command from `buffer`.
 *
 * @return false when no complete command is there
 */
bool splitColon(std::string& buffer, std::string& line)
{
    for(;;)
    {
        const std::size_t end = buffer.find(':');
        if(end == std::string::npos)
            return false;
        line = buffer.substr(0, end);
        buffer.erase(0, end + 1);
        line.erase(std::remove_if(line.begin(), line.end(),
                                  [](char c) { return c == '\r' || c == '\n' || c == ' '; }), line.end());
        if(!line.empty())
            return true;
    }
}

/**
 * @brief Faraday cup controller (fc.proto): cups moved in and out, and a beam
 *        current.
 */
struct FaradayCup : Device
{
    bool cupIn[10][10] = {};      ///< [channel A][cup F]
    long beam = 42357;

    bool nextCommand(std::string& b, std::string& l) override { return splitColon(b, l); }
    /** @brief Replies end with ':'. */
    std::string replyTerminator() const override { return ":"; }

    std::string answer(const std::string& cmd, bool& reply) override
    {
        reply = false;
        int a = 0, f = 0, g = 0, c = 0;
        if(std::sscanf(cmd.c_str(), "@A%1dF%1dG%1dC%1d", &a, &f, &g, &c) == 4)
        {
            cupIn[a][f] = c != 0;
            return std::string();
        }
        if(std::sscanf(cmd.c_str(), "@A%1dF%1dG%1dS%1d", &a, &f, &g, &c) == 4)
        {
            bool any = false;
            for(int k = 0; k < 10; ++k) any = any || cupIn[a][k];
            const long counts = any ? std::max(0L, beam + static_cast<long>(std::rand() % 41) - 20) : 0;
            char b[32];
            std::snprintf(b, sizeof b, "@%1d%1d%1d%04d%05ld", a, any ? 1 : 0, g, 0, counts % 100000);
            reply = true;
            return b;
        }
        ++errors;
        return std::string();
    }

    /** @brief The cups that are in, for the console. */
    std::string state() const override
    {
        std::string s = "cups in:";
        for(int a = 0; a < 10; ++a)
            for(int f = 0; f < 10; ++f)
                if(cupIn[a][f]) s += " A" + std::to_string(a) + "F" + std::to_string(f);
        return s + "  beam " + std::to_string(beam);
    }

    bool control(const std::string& what, const std::string& rest) override
    {
        if(what == "beam") { beam = std::atol(rest.c_str()); return true; }
        return false;
    }
};

/**
 * @brief BPM channel/gain selector (beam.proto): which BPM, gain and selector
 *        each channel uses.
 */
struct Bpm : Device
{
    std::map<std::string, std::string> selected;   ///< "A1C1" -> "B2G3S1"

    bool nextCommand(std::string& b, std::string& l) override { return splitColon(b, l); }
    /** @brief Replies end with ':'. */
    std::string replyTerminator() const override { return ":"; }

    std::string answer(const std::string& cmd, bool& reply) override
    {
        reply = false;
        int a = 0, c = 0, bb = 0, g = 0, s = 0;
        if(std::sscanf(cmd.c_str(), "@A%1dC%1dB%1dG%1dS%1d", &a, &c, &bb, &g, &s) == 5)
        {
            selected["A" + std::to_string(a) + "C" + std::to_string(c)] =
                "B" + std::to_string(bb) + "G" + std::to_string(g) + "S" + std::to_string(s);
            return std::string();
        }
        ++errors;
        return std::string();
    }

    /** @brief The selections, for the console. */
    std::string state() const override
    {
        std::string s = "selected:";
        for(const auto& kv : selected) s += " " + kv.first + "=" + kv.second;
        return s;
    }
};

/* ---- Main loop ------------------------------------------------------------ */

std::vector<std::unique_ptr<Device>> g_devices;

/** @brief The device listening on `port`, or null. */
Device* byPort(int port)
{
    for(auto& d : g_devices)
        if(d->port == port) return d.get();
    return 0;
}

/** @brief Close every client connection. */
void dropAll()
{
    for(auto& d : g_devices)
    {
        for(int fd : d->clients) ::close(fd);
        d->clients.clear();
        d->buffers.clear();
    }
}

/**
 * @brief A command on the simulator's standard input: get, stats, drop (close
 *        every client), log, mute, delay, unsolicited, quit.
 */
void control(const std::string& line)
{
    std::istringstream in(line);
    std::string first;
    in >> first;
    if(first.empty()) return;
    if(first == "get")
    {
        for(auto& d : g_devices)
            std::printf("%d %-8s %s\n", d->port, d->model.c_str(), d->state().c_str());
    }
    else if(first == "stats")
    {
        for(auto& d : g_devices)
            std::printf("%d %-8s commands %lu replies %lu errors %lu clients %zu\n", d->port, d->model.c_str(),
                        d->commands, d->replies, d->errors, d->clients.size());
    }
    else if(first == "drop") { dropAll(); std::printf("ok\n"); }
    else if(first == "log") { std::string v; in >> v; g_log = onOff(v); std::printf("ok\n"); }
    else if(first == "quit") std::exit(0);
    else if(Device* d = byPort(std::atoi(first.c_str())))
    {
        std::string what, rest;
        in >> what;
        std::getline(in, rest);
        if(!rest.empty() && rest[0] == ' ') rest.erase(0, 1);
        bool ok = true;
        if(what == "mute") d->mute = onOff(rest);
        else if(what == "delay") d->delayMs = std::max(0, std::atoi(rest.c_str()));
        else if(what == "unsolicited")
        {
            const std::string msg = rest + d->replyTerminator();
            for(int fd : d->clients) (void)!::write(fd, msg.data(), msg.size());
        }
        else ok = d->control(what, rest);
        std::printf(ok ? "ok\n" : "unknown control for %s: %s\n", d->model.c_str(), what.c_str());
    }
    else
        std::printf("unknown control '%s'\n", first.c_str());
    std::fflush(stdout);
}

/** @brief A new device of `model` (sys9100, psc232, fc, bpm), or null. */
std::unique_ptr<Device> makeDevice(const std::string& model)
{
    if(model == "sys9100") return std::unique_ptr<Device>(new Sys9100);
    if(model == "psc232") return std::unique_ptr<Device>(new Psc232);
    if(model == "fc") return std::unique_ptr<Device>(new FaradayCup);
    if(model == "bpm") return std::unique_ptr<Device>(new Bpm);
    return std::unique_ptr<Device>();
}

/**
 * @brief Print the command line.
 *
 * @return `rc`
 */
int usage(const char* argv0, int rc)
{
    std::fprintf(rc ? stderr : stdout,
                 "usage: %s --dev MODEL:PORT [--dev MODEL:PORT ...] [--bind 127.0.0.1] [--slew A/s] [--quiet]\n"
                 "  MODEL: sys9100 (SYS9100.proto), psc232 (steerer.proto), fc (fc.proto), bpm (beam.proto)\n",
                 argv0);
    return rc;
}

} // namespace

int main(int argc, char** argv)
{
    std::string bind = "127.0.0.1";
    double slew = 10;
    bool quiet = false;
    std::vector<std::pair<std::string, int>> specs;
    for(int i = 1; i < argc; ++i)
    {
        const std::string a = argv[i];
        if(a == "--dev" && i + 1 < argc)
        {
            const std::string s = argv[++i];
            const std::size_t colon = s.find(':');
            if(colon == std::string::npos) return usage(argv[0], 2);
            specs.push_back({ s.substr(0, colon), std::atoi(s.c_str() + colon + 1) });
        }
        else if(a == "--bind" && i + 1 < argc) bind = argv[++i];
        else if(a == "--slew" && i + 1 < argc) slew = std::atof(argv[++i]);
        else if(a == "--quiet") quiet = true;
        else return usage(argv[0], a == "-h" || a == "--help" ? 0 : 2);
    }
    if(specs.empty()) return usage(argv[0], 2);

    signal(SIGPIPE, SIG_IGN);
    for(const auto& s : specs)
    {
        std::unique_ptr<Device> d = makeDevice(s.first);
        if(!d) { std::fprintf(stderr, "unknown model '%s'\n", s.first.c_str()); return 2; }
        d->model = s.first;
        d->port = s.second;
        if(Sys9100* p = dynamic_cast<Sys9100*>(d.get())) p->slew = slew;
        const int ls = ::socket(AF_INET, SOCK_STREAM, 0);
        int one = 1;
        ::setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
        sockaddr_in addr = sockaddr_in();
        addr.sin_family = AF_INET;
        addr.sin_port = htons(static_cast<uint16_t>(d->port));
        if(::inet_pton(AF_INET, bind.c_str(), &addr.sin_addr) != 1 ||
           ::bind(ls, reinterpret_cast<sockaddr*>(&addr), sizeof addr) != 0 || ::listen(ls, 8) != 0)
        {
            std::fprintf(stderr, "cannot listen on %s:%d: %s\n", bind.c_str(), d->port, std::strerror(errno));
            return 1;
        }
        d->listenFd = ls;
        if(!quiet) std::printf("%-8s simulator on %s:%d\n", d->model.c_str(), bind.c_str(), d->port);
        g_devices.push_back(std::move(d));
    }
    std::fflush(stdout);

    std::string stdinLine;
    bool stdinOpen = true;
    long long last = nowMs();
    for(;;)
    {
        /* Poll set: stdin, then per device its listener and its clients. */
        std::vector<pollfd> fds;
        fds.push_back({ stdinOpen ? 0 : -1, POLLIN, 0 });
        for(auto& d : g_devices)
        {
            fds.push_back({ d->listenFd, POLLIN, 0 });
            for(int c : d->clients) fds.push_back({ c, POLLIN, 0 });
        }
        ::poll(fds.data(), fds.size(), 20);
        const long long now = nowMs();
        for(auto& d : g_devices) d->advance((now - last) / 1000.0);
        last = now;

        if(fds[0].revents & (POLLIN | POLLHUP))
        {
            char ch;
            if(::read(0, &ch, 1) <= 0) stdinOpen = false;   // keep serving
            else if(ch == '\n') { control(stdinLine); stdinLine.clear(); continue; }
            else stdinLine += ch;
        }

        std::size_t k = 1;
        for(auto& d : g_devices)
        {
            const pollfd& lp = fds[k++];
            const std::size_t nClients = d->clients.size();
            std::vector<short> ev(nClients);
            for(std::size_t c = 0; c < nClients; ++c) ev[c] = fds[k++].revents;
            for(std::size_t c = nClients; c-- > 0;)
            {
                if(!(ev[c] & (POLLIN | POLLHUP | POLLERR))) continue;
                char buf[512];
                const ssize_t n = ::read(d->clients[c], buf, sizeof buf);
                if(n <= 0)
                {
                    ::close(d->clients[c]);
                    d->clients.erase(d->clients.begin() + static_cast<long>(c));
                    d->buffers.erase(d->buffers.begin() + static_cast<long>(c));
                    continue;
                }
                d->buffers[c].append(buf, static_cast<std::size_t>(n));
                std::string cmd;
                while(d->nextCommand(d->buffers[c], cmd))
                {
                    ++d->commands;
                    bool reply = false;
                    const std::string a = d->answer(cmd, reply);
                    if(g_log)
                        std::printf("%8.3f %d %s <- %s%s%s\n", (nowMs() - g_start) / 1000.0, d->port, d->model.c_str(),
                                    cmd.c_str(), reply ? "  -> " : "", reply ? a.c_str() : "");
                    if(!reply || d->mute) continue;
                    if(d->delayMs > 0) ::usleep(static_cast<useconds_t>(d->delayMs) * 1000);
                    const std::string out = a + d->replyTerminator();
                    (void)!::write(d->clients[c], out.data(), out.size());
                    ++d->replies;
                }
                if(g_log) std::fflush(stdout);
            }
            if(lp.revents & POLLIN)
            {
                const int c = ::accept(d->listenFd, 0, 0);
                if(c >= 0)
                {
                    int one = 1;
                    ::setsockopt(c, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
                    d->clients.push_back(c);
                    d->buffers.push_back(std::string());
                }
            }
        }
    }
}
