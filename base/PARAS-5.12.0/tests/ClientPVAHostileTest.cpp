// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ClientPVAHostileTest.cpp
 * @brief ClientPVAHostileTest: the pvAccess client (Client/ClientPVA.cpp)
 *        against a scripted fake server in this process, so that the client's
 *        error and edge paths run (MC/DC): replies a real server does not send.
 *
 * The fake server answers UDP searches and runs several TCP listeners:
 *   main      channel scenarios chosen by name (below), echo probes, a bounce
 *   refuse    VALIDATED with an error status
 *   garbage   a header without the 0xCA magic
 *   bigend    a big-endian data message
 *   huge      a header announcing 512 MiB
 *   segment   the CREATE_CHANNEL reply in three segments, then closes
 *   silent    validates, then never answers (no-response timeout, probe)
 * Search replies that must be ignored: found = false, protocol "udp", a
 * short datagram, a wrong command, an unknown search ID.
 * Channel scenarios on `main`:
 *   D        NTScalar double: get, put, monitor (full, partial, bad bitset,
 *            unknown ioid, server end), MESSAGE, unknown ioid/cid replies
 *   WARN / ERR / ZERO   GET answered with a warning / error / type-0 status
 *   GERR     GET INIT refused (after the connect GET)
 *   NOCH     CREATE_CHANNEL refused
 *   RPC      no value (connect GET refused): RPC good; RPCBAD bad result;
 *            RPCERR RPC INIT refused
 *   BADDESC  undecodable type in the connect GET; BADDATA undecodable value
 *   ENUM     enum_t value: put by name, by number, by an unknown name
 *   NOVAL    no value field (put refused); structure array; Structure API
 *   KILL     the server destroys the channel
 */
#include "ParasClient.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cerrno>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace paras::client;

static int g_checks = 0, g_failures = 0;
#define CHECK(cond) do { ++g_checks; if(!(cond)) { ++g_failures; \
    std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); std::fflush(stdout); } } while(0)

/**
 * @brief Poll `condition` until it is true or the time is up.
 *
 * @return true when it became true
 */
template<typename F>
static bool waitFor(F condition, double seconds)
{
    const auto end = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
    while(std::chrono::steady_clock::now() < end)
    {
        if(condition())
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return condition();
}

// ---------------------------------------------------------------------------
// Encoding
// ---------------------------------------------------------------------------

/** @brief Builds pvAccess messages byte by byte (little-endian unless be*). */
struct M
{
    std::vector<uint8_t> b;
    /** @brief Append a byte. */
    M& u8(uint8_t v) { b.push_back(v); return *this; }
    /** @brief Append 16 bits little-endian. */
    M& u16(uint16_t v) { u8(v & 0xFF); return u8(v >> 8); }
    /** @brief Append 16 bits big-endian. */
    M& be16(uint16_t v) { u8(v >> 8); return u8(v & 0xFF); }
    /** @brief Append 32 bits big-endian. */
    M& be32(uint32_t v) { for(int i = 3; i >= 0; --i) u8(static_cast<uint8_t>(v >> (8 * i))); return *this; }
    /** @brief Append 32 bits little-endian. */
    M& u32(uint32_t v) { for(int i = 0; i < 4; ++i) u8(static_cast<uint8_t>(v >> (8 * i))); return *this; }
    /** @brief Append a double little-endian. */
    M& f64(double d) { uint64_t v; std::memcpy(&v, &d, 8); for(int i = 0; i < 8; ++i) u8(static_cast<uint8_t>(v >> (8 * i))); return *this; }
    /** @brief Append a pvData size. */
    M& size(uint32_t n) { if(n < 254) return u8(static_cast<uint8_t>(n)); u8(254); return u32(n); }
    /** @brief Append a pvData string. */
    M& str(const std::string& s) { size(static_cast<uint32_t>(s.size())); b.insert(b.end(), s.begin(), s.end()); return *this; }
    /** @brief Append raw bytes. */
    M& raw(const std::vector<uint8_t>& v) { b.insert(b.end(), v.begin(), v.end()); return *this; }
    /** @brief Append an OK status. */
    M& ok() { return u8(0xFF); }
    /** @brief Append a status of `type` with `msg`. */
    M& status(uint8_t type, const std::string& msg) { u8(type); str(msg); return str(""); }
};

/** @brief Types. */
static std::vector<uint8_t> scalarType()
{
    M m;
    m.u8(0x80).str("epics:nt/NTScalar:1.0").size(2);
    m.str("value").u8(0x43);
    m.str("alarm").u8(0x80).str("alarm_t").size(3).str("severity").u8(0x22).str("status").u8(0x22).str("message").u8(0x60);
    return m.b;
}
/** @brief The data of an NTScalar double with an alarm. */
static std::vector<uint8_t> scalarData(double v, int sev, const std::string& msg)
{
    M m;
    m.f64(v).u32(static_cast<uint32_t>(sev)).u32(3).str(msg);
    return m.b;
}
/** @brief The type of an NTEnum. */
static std::vector<uint8_t> enumType()
{
    M m;
    m.u8(0x80).str("epics:nt/NTEnum:1.0").size(1);
    m.str("value").u8(0x80).str("enum_t").size(2).str("index").u8(0x22).str("choices").u8(0x68);
    return m.b;
}
/** @brief The data of an NTEnum at `index` (states Off, On, Fault). */
static std::vector<uint8_t> enumData(int index)
{
    M m;
    m.u32(static_cast<uint32_t>(index)).size(3).str("Off").str("On").str("Fault");
    return m.b;
}
/**
 * @brief value structures that look like enum_t but are not: enum_t without
 *        choices (FAKEENUM), index and choices under another ID (IDXCH).
 */
static std::vector<uint8_t> lookalikeType(bool enumId)
{
    M m;
    m.u8(0x80).str("epics:nt/NTEnum:1.0").size(1);
    if(enumId)
        m.str("value").u8(0x80).str("enum_t").size(1).str("index").u8(0x22);
    else
        m.str("value").u8(0x80).str("choice_t").size(2).str("index").u8(0x22).str("choices").u8(0x68);
    return m.b;
}
/**
 * @brief Data that looks like an enum without being one (`enumId`: with the
 *        NTEnum type ID).
 */
static std::vector<uint8_t> lookalikeData(bool enumId)
{
    M m;
    m.u32(1);
    if(!enumId)
        m.size(2).str("x").str("y");
    return m.b;
}
/** @brief A structure type without a value field. */
static std::vector<uint8_t> novalType()
{
    M m;
    m.u8(0x80).str("paras:test/NoValue:1.0").size(3);
    m.str("x").u8(0x43);
    m.str("arr").u8(0x88).u8(0x80).str("elem_t").size(2).str("a").u8(0x43).str("name").u8(0x60);
    m.str("tags").u8(0x68);
    return m.b;
}
/** @brief Data for that type. */
static std::vector<uint8_t> novalData()
{
    M m;
    m.f64(2.5);
    m.size(3).u8(1).f64(1.0).str("one").u8(0).u8(1).f64(3.0).str("three");   // middle element null
    m.size(2).str("a").str("b");
    return m.b;
}
/** @brief The type of an RPC result (NTScalar double). */
static std::vector<uint8_t> rpcResultType()
{
    M m;
    m.u8(0x80).str("epics:nt/NTScalar:1.0").size(1).str("value").u8(0x43);
    return m.b;
}

// ---------------------------------------------------------------------------
// The fake server
// ---------------------------------------------------------------------------

/** @brief A TCP socket listening on a free local port (returned in `port`). */
static int listenOn(uint16_t& port)
{
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    int one = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    sockaddr_in a = sockaddr_in();
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    a.sin_port = 0;
    ::bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof a);
    ::listen(fd, 8);
    socklen_t len = sizeof a;
    ::getsockname(fd, reinterpret_cast<sockaddr*>(&a), &len);
    port = ntohs(a.sin_port);
    return fd;
}

/**
 * @brief Read exactly `n` bytes from socket `fd`.
 *
 * @return false when the peer closed or an error occurred
 */
static bool readAll(int fd, uint8_t* p, std::size_t n)
{
    std::size_t got = 0;
    while(got < n)
    {
        const ssize_t k = ::recv(fd, p + got, n - got, 0);
        if(k <= 0)
            return false;
        got += static_cast<std::size_t>(k);
    }
    return true;
}

static void sendMsg(int fd, uint8_t cmd, const std::vector<uint8_t>& payload, uint8_t flags = 0x40)
{
    M h;
    h.u8(0xCA).u8(2).u8(flags).u8(cmd).u32(static_cast<uint32_t>(payload.size()));
    h.raw(payload);
    ::send(fd, &h.b[0], h.b.size(), MSG_NOSIGNAL);
}

/** @brief Send a control message `cmd` with no payload. */
static void sendControl(int fd, uint8_t cmd)
{
    const uint8_t h[8] = { 0xCA, 2, 0x41, cmd, 0, 0, 0, 0 };
    ::send(fd, h, 8, MSG_NOSIGNAL);
}

/** @brief Reads pvAccess messages byte by byte (0 past the end). */
struct Reader
{
    const std::vector<uint8_t>& b;
    std::size_t at;
    /** @brief A reader over `v`. */
    explicit Reader(const std::vector<uint8_t>& v) : b(v), at(0) {}
    /** @brief A byte. */
    uint8_t u8() { return at < b.size() ? b[at++] : 0; }
    /** @brief 16 bits little-endian. */
    uint16_t u16() { uint16_t v = u8(); return static_cast<uint16_t>(v | (u8() << 8)); }
    /** @brief 32 bits little-endian. */
    uint32_t u32() { uint32_t v = 0; for(int i = 0; i < 4; ++i) v |= static_cast<uint32_t>(u8()) << (8 * i); return v; }
    /** @brief 16 bits big-endian. */
    uint16_t be16() { uint16_t v = static_cast<uint16_t>(u8() << 8); return static_cast<uint16_t>(v | u8()); }
    /** @brief 32 bits big-endian. */
    uint32_t be32() { uint32_t v = 0; for(int i = 0; i < 4; ++i) v = (v << 8) | u8(); return v; }
    /** @brief A pvData size. */
    uint32_t size() { const uint8_t s = u8(); return s < 254 ? s : u32(); }
    /** @brief A pvData string. */
    std::string str() { const uint32_t n = size(); std::string s; for(uint32_t i = 0; i < n && at < b.size(); ++i) s += static_cast<char>(b[at++]); return s; }
};

/**
 * @brief How a fake server port behaves: normal, refusing, garbage, big-endian,
 *        huge messages, segmented, silent, dropping, cutting, or no status.
 */
enum Mode { MAIN, REFUSE, GARBAGE, BIGEND, HUGE, SEGMENT, SILENT, DROP, CUT, NOSTATUS, NMODES };
static const char* kModeNames[NMODES] = { "main", "refuse", "garbage", "bigend", "huge", "segment", "silent", "drop", "cut", "nostatus" };

/**
 * @brief A fake pvAccess server that misbehaves on purpose, one TCP port per
 *        Mode.
 */
struct Server
{
    int listenFd[NMODES];
    uint16_t tcpPort[NMODES];
    int udpFd;
    uint16_t udpPort;
    std::atomic<bool> stop;
    std::vector<std::thread> threads;
    std::mutex m;
    std::map<std::string, int> counters;    ///< events seen, by name
    std::vector<int> clientFds;

    /** @brief Count one more `what` (thread-safe). */
    void count(const std::string& what) { std::lock_guard<std::mutex> l(m); ++counters[what]; }
    /** @brief How many `what` were counted. */
    int seen(const std::string& what) { std::lock_guard<std::mutex> l(m); return counters[what]; }

    /** @brief Open the ports and start the threads. */
    void start()
    {
        stop = false;
        for(int i = 0; i < NMODES; ++i)
            listenFd[i] = listenOn(tcpPort[i]);
        udpFd = ::socket(AF_INET, SOCK_DGRAM, 0);
        sockaddr_in a = sockaddr_in();
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        ::bind(udpFd, reinterpret_cast<sockaddr*>(&a), sizeof a);
        socklen_t len = sizeof a;
        ::getsockname(udpFd, reinterpret_cast<sockaddr*>(&a), &len);
        udpPort = ntohs(a.sin_port);
        timeval tv = { 0, 100000 };
        ::setsockopt(udpFd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        threads.push_back(std::thread([this]() { udpLoop(); }));
        for(int i = 0; i < NMODES; ++i)
            threads.push_back(std::thread([this, i]() { acceptLoop(static_cast<Mode>(i)); }));
    }

    /** @brief Stop the fake server: close its sockets and join its threads. */
    void shutdownAll()
    {
        stop = true;
        for(int i = 0; i < NMODES; ++i)
        {
            ::shutdown(listenFd[i], SHUT_RDWR);
            ::close(listenFd[i]);
        }
        {
            std::lock_guard<std::mutex> l(m);
            for(std::size_t i = 0; i < clientFds.size(); ++i)
                ::shutdown(clientFds[i], SHUT_RDWR);
        }
        for(std::size_t i = 0; i < threads.size(); ++i)
            threads[i].join();
        ::close(udpFd);
    }

    /**
     * @brief Which listener serves a channel: "mode/NAME" or just "NAME"
     *        (main).
     */
    static Mode modeOf(const std::string& name)
    {
        for(int i = 1; i < NMODES; ++i)
            if(name.compare(0, std::strlen(kModeNames[i]) + 1, std::string(kModeNames[i]) + "/") == 0)
                return static_cast<Mode>(i);
        return MAIN;
    }

    /** @brief The fake server's UDP thread: answers searches. */
    void udpLoop()
    {
        uint8_t buf[2048];
        while(!stop)
        {
            sockaddr_in from = sockaddr_in();
            socklen_t len = sizeof from;
            const ssize_t n = ::recvfrom(udpFd, buf, sizeof buf, 0, reinterpret_cast<sockaddr*>(&from), &len);
            if(n < 8 || buf[3] != 0x03)
                continue;
            std::vector<uint8_t> v(buf + 8, buf + n);
            Reader r(v);
            /* Search messages are big-endian (header flag 0x80). */
            const uint32_t seq = r.be32();
            r.u8(); r.u8(); r.u8(); r.u8();             // flags, reserved
            for(int i = 0; i < 16; ++i) r.u8();          // response address
            r.u16();   // response port: the client listens where it sends from, so answer the sender
            const uint32_t nproto = r.size();
            for(uint32_t i = 0; i < nproto; ++i) r.str();
            const uint16_t nch = r.be16();
            for(uint16_t i = 0; i < nch; ++i)
            {
                const uint32_t id = r.be32();
                const std::string name = r.str();
                if(name.empty())
                    break;
                count("search " + name);
                reply(from, seq, id, name);
            }
        }
    }

    void respond(const sockaddr_in& to, uint32_t seq, uint32_t id, uint16_t port, const std::string& proto,
                 bool found, uint8_t cmd = 0x04, bool shortDatagram = false, bool zeroAddress = false)
    {
        M p;
        for(int i = 0; i < 12; ++i) p.u8(static_cast<uint8_t>(i));
        p.be32(seq);
        for(int i = 0; i < 10; ++i) p.u8(0);
        p.u8(0xFF).u8(0xFF);
        if(zeroAddress) { p.u8(0).u8(0).u8(0).u8(0); }
        else { p.u8(127).u8(0).u8(0).u8(1); }
        p.be16(port).str(proto).u8(found ? 1 : 0).be16(1).be32(id);
        M h;
        h.u8(0xCA).u8(2).u8(0xC0).u8(cmd).be32(static_cast<uint32_t>(p.b.size())).raw(p.b);
        const std::size_t n = shortDatagram ? 6 : h.b.size();
        const ssize_t sent = ::sendto(udpFd, &h.b[0], n, 0, reinterpret_cast<const sockaddr*>(&to), sizeof to);
        if(sent < 0)
            count(std::string("sendto failed: ") + std::strerror(errno) + " port " + std::to_string(ntohs(to.sin_port)));
    }

    /** @brief Answer search `seq` for `name` (search id `id`) to `from`. */
    void reply(const sockaddr_in& from, uint32_t seq, uint32_t id, const std::string& name)
    {
        if(name == "IGNORED")
        {
            respond(from, seq, id, tcpPort[MAIN], "tcp", false);            // not found
            respond(from, seq, id, tcpPort[MAIN], "udp", true);             // other protocol
            respond(from, seq, id, tcpPort[MAIN], "tcp", true, 0x04, true); // too short
            respond(from, seq, id, tcpPort[MAIN], "tcp", true, 0x05);       // other command
            respond(from, seq, id + 1000, tcpPort[MAIN], "tcp", true);      // unknown search ID
            return;
        }
        if(name == "NOSERVER")
            return;
        /* Zero server address: the sender's; port 0: the configured default. */
        const Mode mode = modeOf(name);
        respond(from, seq, id, tcpPort[mode], "", true, 0x04, false, name == "ZEROADDR");
        if(name == "D")   // a second answer for a channel already connecting: ignored
            respond(from, seq, id, tcpPort[mode], "tcp", true);
    }

    /**
     * @brief Accept connections on the port of `mode` and serve each on its own
     *        thread.
     */
    void acceptLoop(Mode mode)
    {
        std::vector<std::thread> conns;
        while(!stop)
        {
            const int fd = ::accept(listenFd[mode], 0, 0);
            if(fd < 0)
                break;
            int one = 1;
            ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
            {
                std::lock_guard<std::mutex> l(m);
                clientFds.push_back(fd);
            }
            count(std::string("accept ") + kModeNames[mode]);
            conns.push_back(std::thread([this, fd, mode]() { serve(fd, mode); ::close(fd); }));
        }
        for(std::size_t i = 0; i < conns.size(); ++i)
            conns[i].join();
    }

    void serve(int fd, Mode mode);
};

/** @brief What the fake server knows of a channel on a connection. */
struct ChannelState
{
    std::string name;
    uint32_t cid;
    int gets;
};

/** @brief Serve one client connection as `mode` says. */
void Server::serve(int fd, Mode mode)
{
    sendControl(fd, 2);   // set byte order (little endian)
    M v;
    v.u32(16384).u16(0x7FFF).size(1).str("anonymous");
    sendMsg(fd, 0x01, v.b);
    std::map<uint32_t, ChannelState> bySid;
    std::map<uint32_t, uint32_t> ioidSid;
    std::map<uint32_t, int> ioidKind;    // command of the request
    uint32_t nextSid = 100;
    for(;;)
    {
        uint8_t h[8];
        if(!readAll(fd, h, 8))
            return;
        const uint32_t n = h[4] | (h[5] << 8) | (h[6] << 16) | (static_cast<uint32_t>(h[7]) << 24);
        std::vector<uint8_t> p(n);
        if(n && !readAll(fd, &p[0], n))
            return;
        const uint8_t cmd = h[3];
        Reader r(p);
        if(cmd == 0x02)   // echo: answer it (twice on main, to test the bounce rule)
        {
            count(std::string("echo ") + kModeNames[mode]);
            if(mode == SILENT)
                continue;
            sendMsg(fd, 0x02, p);
            continue;
        }
        if(cmd == 0x01)   // the client's validation
        {
            count(std::string("validation ") + kModeNames[mode]);
            if(mode == REFUSE) { M s; s.status(2, "not welcome"); sendMsg(fd, 0x09, s.b); continue; }
            if(mode == NOSTATUS) { sendMsg(fd, 0x09, std::vector<uint8_t>()); continue; }
            if(mode == CUT)
            {
                /* A header announcing 100 bytes, 10 of them, then the end. */
                M ok; ok.ok(); sendMsg(fd, 0x09, ok.b);
                const uint8_t head[8] = { 0xCA, 2, 0x40, 0x12, 100, 0, 0, 0 };
                ::send(fd, head, 8, MSG_NOSIGNAL);
                ::send(fd, std::vector<uint8_t>(10, 0).data(), 10, MSG_NOSIGNAL);
                ::shutdown(fd, SHUT_RDWR);
                return;
            }
            M s; s.ok(); sendMsg(fd, 0x09, s.b);
            if(mode == GARBAGE) { const uint8_t bad[8] = { 0x12, 2, 0, 0x12, 0, 0, 0, 0 }; ::send(fd, bad, 8, MSG_NOSIGNAL); }
            if(mode == BIGEND) { const uint8_t big[8] = { 0xCA, 2, 0xC0, 0x12, 0, 0, 0, 0 }; ::send(fd, big, 8, MSG_NOSIGNAL); }
            if(mode == HUGE) { const uint8_t big[8] = { 0xCA, 2, 0x40, 0x12, 0, 0, 0, 0x20 }; ::send(fd, big, 8, MSG_NOSIGNAL); }
            if(mode == MAIN)
            {
                /* A server probe; then the same bytes again at once, which the
                 * client takes for its answer bouncing back. */
                M probe; probe.str("server-probe");
                sendMsg(fd, 0x02, probe.b);
                sendMsg(fd, 0x02, probe.b);
                /* Replies for things the client never asked for. */
                M unknownCreate; unknownCreate.u32(99999).u32(1).ok();
                sendMsg(fd, 0x07, unknownCreate.b);
                M shortCreate; shortCreate.u32(1);
                sendMsg(fd, 0x07, shortCreate.b);
                M unknownIoid; unknownIoid.u32(77777).u8(0x00).ok();
                sendMsg(fd, 0x0A, unknownIoid.b);
                M shortIoid; shortIoid.u8(1);
                sendMsg(fd, 0x0A, shortIoid.b);
                M shortDestroy; shortDestroy.u32(1);
                sendMsg(fd, 0x08, shortDestroy.b);
                M otherDestroy; otherDestroy.u32(5).u32(424242);
                sendMsg(fd, 0x08, otherDestroy.b);
                sendMsg(fd, 0x08, std::vector<uint8_t>());                  // empty destroy
                M createNoStatus; createNoStatus.u32(99999).u32(7);
                sendMsg(fd, 0x07, createNoStatus.b);                        // no status
                M ioidOnly; ioidOnly.u32(77777);
                sendMsg(fd, 0x0A, ioidOnly.b);                              // no subcommand
                M msg; msg.u32(1).u8(1).str("hello from the server");
                sendMsg(fd, 0x12, msg.b);
                sendMsg(fd, 0x55, std::vector<uint8_t>(3, 0));   // unknown command
            }
            continue;
        }
        if(mode == SILENT)
            continue;
        if(cmd == 0x07)   // create channel
        {
            r.u16();
            const uint32_t cid = r.u32();
            std::string name = r.str();
            count("create " + name);
            const std::string base = name.substr(name.find('/') == std::string::npos ? 0 : name.find('/') + 1);
            if(base == "NOCH")
            {
                M s; s.u32(cid).u32(0).status(2, "no such channel");
                sendMsg(fd, 0x07, s.b);
                continue;
            }
            const uint32_t sid = nextSid++;
            bySid[sid] = ChannelState{ base, cid, 0 };
            M s; s.u32(cid).u32(sid).ok();
            if(mode == SEGMENT)
            {
                /* first, middle, last */
                std::vector<uint8_t> a(s.b.begin(), s.b.begin() + 3), b(s.b.begin() + 3, s.b.begin() + 6),
                    c(s.b.begin() + 6, s.b.end());
                sendMsg(fd, 0x07, a, 0x50);
                sendMsg(fd, 0x07, b, 0x70);
                sendMsg(fd, 0x07, c, 0x60);
                continue;
            }
            sendMsg(fd, 0x07, s.b);
            if(base == "DUP")
                sendMsg(fd, 0x07, s.b);   // again: the channel is no longer connecting
            if(base == "KILL")
            {
                std::thread([this, fd, sid, cid]() {
                    std::this_thread::sleep_for(std::chrono::milliseconds(300));
                    M d; d.u32(sid).u32(cid);
                    sendMsg(fd, 0x08, d.b);
                }).detach();
            }
            continue;
        }
        if(cmd == 0x08)   // destroy channel
        {
            const uint32_t sid = r.u32();
            count("destroy " + bySid[sid].name);
            continue;
        }
        if(cmd == 0x0F)   // destroy request
        {
            count("destroy request");
            continue;
        }
        if(cmd != 0x0A && cmd != 0x0B && cmd != 0x0D && cmd != 0x14)
            continue;
        const uint32_t sid = r.u32();
        const uint32_t ioid = r.u32();
        const uint8_t sub = r.u8();
        if(bySid.find(sid) == bySid.end())
            continue;
        ChannelState& ch = bySid[sid];
        const std::string& nm = ch.name;
        count("cmd " + std::to_string(cmd) + " sub " + std::to_string(sub) + " " + nm);
        const std::vector<uint8_t> type = nm == "ENUM" ? enumType() : nm == "NOVAL" ? novalType()
                                        : nm == "FAKEENUM" ? lookalikeType(true) : nm == "IDXCH" ? lookalikeType(false) : scalarType();
        M o;
        o.u32(ioid).u8(sub);
        if(sub & 0x08)   // INIT
        {
            ioidSid[ioid] = sid;
            ioidKind[ioid] = cmd;
            if(cmd == 0x0A && ch.gets++ == 0)   // the connect GET
            {
                if(nm.compare(0, 3, "RPC") == 0) { o.status(2, "an RPC service has no value"); sendMsg(fd, cmd, o.b); continue; }
                if(nm == "BADDESC") { o.ok().u8(0x80).str("t").size(5).str("v"); sendMsg(fd, cmd, o.b); continue; }
            }
            else if(cmd == 0x0A && nm == "GERR") { o.status(2, "get refused"); sendMsg(fd, cmd, o.b); continue; }
            if(cmd == 0x0B && nm == "PERR") { o.status(2, "put refused"); sendMsg(fd, cmd, o.b); continue; }
            if(cmd == 0x0B && nm == "PBADDESC") { o.ok().u8(0x80).str("t").size(9); sendMsg(fd, cmd, o.b); continue; }
            if(cmd == 0x0A && nm == "STTRUNC" && ch.gets > 1) { o.u8(2).str("no call tree"); sendMsg(fd, cmd, o.b); continue; }
            if(cmd == 0x14)
            {
                if(nm == "RPCERR") o.status(2, "rpc refused"); else o.ok();
                sendMsg(fd, cmd, o.b);
                continue;
            }
            o.ok().raw(type);
            sendMsg(fd, cmd, o.b);
            continue;
        }
        if(cmd == 0x0D)   // monitor start: updates
        {
            if(!(sub & 0x40))
                continue;
            count("monitor start " + nm);
            std::thread([this, fd, ioid, nm]() {
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
                M full; full.u32(ioid).u8(0).size(1).u8(0x01).raw(nm == "ENUM" ? enumData(2) : scalarData(1.25, 0, "NO_ALARM")).size(0);
                sendMsg(fd, 0x0D, full.b);
                M part; part.u32(ioid).u8(0).size(1).u8(0x02).f64(2.5).size(0);   // value only
                sendMsg(fd, 0x0D, part.b);
                M bad; bad.u32(ioid).u8(0).size(200).u8(0x01);                     // bitset longer than the message
                sendMsg(fd, 0x0D, bad.b);
                M alarmOnly; alarmOnly.u32(ioid).u8(0).size(1).u8(0x08).u32(2).size(0);   // alarm.severity
                sendMsg(fd, 0x0D, alarmOnly.b);
                M cutNested; cutNested.u32(ioid).u8(0).size(1).u8(0x20);           // alarm.message, no data
                sendMsg(fd, 0x0D, cutNested.b);
                M alarmAll; alarmAll.u32(ioid).u8(0).size(1).u8(0x04).u32(1).u32(4).str("HIGH").size(0);   // all of alarm
                sendMsg(fd, 0x0D, alarmAll.b);
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
                M end; end.u32(ioid).u8(0x10);
                sendMsg(fd, 0x0D, end.b);
                M after; after.u32(ioid).u8(0).size(1).u8(0x02).f64(9.0).size(0);  // after the end: unknown
                sendMsg(fd, 0x0D, after.b);
            }).detach();
            continue;
        }
        /* Execute. On the drop listener: never answered; the connection closes. */
        if(mode == DROP && !(cmd == 0x0A && ch.gets == 1))   // the connect GET is answered
        {
            count("drop exec " + std::to_string(cmd));
            if(seen("drop exec 10") >= 1 && seen("drop exec 11") >= 1 && seen("drop exec 20") >= 1)
            {
                ::shutdown(fd, SHUT_RDWR);
                return;
            }
            continue;
        }
        /* Execute. */
        if(cmd == 0x0B)
        {
            /* The client's put: bitset and data; the value goes back in the reply. */
            const uint32_t nb = r.size();
            std::vector<uint8_t> bits;
            for(uint32_t i = 0; i < nb; ++i) bits.push_back(r.u8());
            std::string seen;
            for(std::size_t i = r.at; i < p.size(); ++i) { char x[4]; std::snprintf(x, sizeof x, "%02x", p[i]); seen += x; }
            count("put " + nm + " " + seen);
            o.ok();
            sendMsg(fd, cmd, o.b);
            continue;
        }
        if(cmd == 0x14)
        {
            count("rpc exec " + nm);
            if(nm == "RPCBAD") { o.ok().u8(0x80).str("x").size(9); sendMsg(fd, cmd, o.b); continue; }
            if(nm == "RPCNULL") { o.ok().u8(0xFF); sendMsg(fd, cmd, o.b); continue; }
            if(nm == "RPCEXECERR") { o.status(2, "rpc failed"); sendMsg(fd, cmd, o.b); continue; }
            o.ok().raw(rpcResultType()).f64(42.0);
            sendMsg(fd, cmd, o.b);
            continue;
        }
        /* GET execute. */
        if(nm == "BADDATA" && ch.gets == 1) { o.ok().size(1).u8(0x01).u8(1); sendMsg(fd, cmd, o.b); continue; }
        if(nm == "WARN" && ch.gets > 1) { o.status(1, "a warning"); }
        else if(nm == "ERR" && ch.gets > 1) { o.status(2, "an error"); sendMsg(fd, cmd, o.b); continue; }
        else if(nm == "ZERO" && ch.gets > 1) { o.status(0, "fine"); }
        else if(nm == "NOBITS" && ch.gets > 1) { o.ok().size(0); sendMsg(fd, cmd, o.b); continue; }
        else if(nm == "BADBITS" && ch.gets > 1) { o.ok().size(50).u8(1); sendMsg(fd, cmd, o.b); continue; }
        else if(nm == "TRUNC" && ch.gets > 1) { o.ok().size(1).u8(0x01).u8(7); sendMsg(fd, cmd, o.b); continue; }
        else o.ok();
        o.size(1).u8(0x01);
        if(nm == "ENUM") o.raw(enumData(1));
        else if(nm == "NOVAL") o.raw(novalData());
        else if(nm == "FAKEENUM" || nm == "IDXCH") o.raw(lookalikeData(nm == "FAKEENUM"));
        else o.raw(scalarData(3.5, 1, "HIGH"));
        sendMsg(fd, cmd, o.b);
    }
}

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------

static Server g_server;

static Config config(double timeout = 30.0)
{
    Config c;
    c.pvaAddressList.assign(1, "127.0.0.1:" + std::to_string(g_server.udpPort));
    c.pvaAutoAddressList = false;
    c.caAddressList.assign(1, "127.0.0.1:1");
    c.caAutoAddressList = false;
    c.defaultProvider = "pva";
    c.connectionTimeout = timeout;
    c.pvaServerPort = g_server.tcpPort[MAIN];
    return c;
}

/**
 * @brief The callbacks may run after a helper gave up waiting, so they keep
 *        their results in shared state, never in the helper's stack frame.
 */
template<typename T>
struct Slot
{
    std::mutex m;
    bool done = false;
    Status st;
    T value;
};

/**
 * @brief A get that waits for its callback.
 *
 * @return false when no answer came in time
 */
static bool getNow(const std::shared_ptr<Channel>& ch, Status& st, Data& d)
{
    std::shared_ptr<Slot<Data> > slot = std::make_shared<Slot<Data> >();
    ch->get([slot](const Status& s, const Data& x) { std::lock_guard<std::mutex> l(slot->m); slot->st = s; slot->value = x; slot->done = true; });
    waitFor([&]() { std::lock_guard<std::mutex> l(slot->m); return slot->done; }, 3.0);
    std::lock_guard<std::mutex> l(slot->m);
    if(slot->done) { st = slot->st; d = slot->value; }
    return slot->done;
}

/**
 * @brief A put that waits for its callback.
 *
 * @return false when no answer came in time
 */
static bool putNow(const std::shared_ptr<Channel>& ch, const Value& v, Status& st)
{
    std::shared_ptr<Slot<int> > slot = std::make_shared<Slot<int> >();
    if(!ch->put(v, [slot](const Status& s) { std::lock_guard<std::mutex> l(slot->m); slot->st = s; slot->done = true; }))
        return false;
    waitFor([&]() { std::lock_guard<std::mutex> l(slot->m); return slot->done; }, 3.0);
    std::lock_guard<std::mutex> l(slot->m);
    if(slot->done) st = slot->st;
    return slot->done;
}

/**
 * @brief An RPC call that waits for its callback.
 *
 * @return false when no answer came in time
 */
static bool rpcNow(const std::shared_ptr<Channel>& ch, const Structure& args, Status& st, Structure& out)
{
    std::shared_ptr<Slot<Structure> > slot = std::make_shared<Slot<Structure> >();
    ch->rpc(args, [slot](const Status& s, const Structure& x) { std::lock_guard<std::mutex> l(slot->m); slot->st = s; slot->value = x; slot->done = true; });
    waitFor([&]() { std::lock_guard<std::mutex> l(slot->m); return slot->done; }, 3.0);
    std::lock_guard<std::mutex> l(slot->m);
    if(slot->done) { st = slot->st; out = slot->value; }
    return slot->done;
}

/** @brief Checks: scalar. */
static void scalarTests(Context& ctx)
{
    std::shared_ptr<Channel> d = ctx.channel("pva://D");
    CHECK(waitFor([&]() { return d->connected(); }, 5));
    CHECK(d->protocol() == "pva" && d->nativeType() != "" && d->elementCount() == 1 && d->writable());
    CHECK(g_server.seen("echo main") >= 1);    // our probe answered once, the bounce not again

    Status st; Data data;
    CHECK(getNow(d, st, data) && st.ok && data.value.toDouble() == 3.5 && data.alarm.severity == 1);
    CHECK(data.alarm.message == "HIGH" && !data.structure.empty());
    CHECK(data.structure.typeId() == "epics:nt/NTScalar:1.0" && data.structure.typeId("alarm") == "alarm_t");
    CHECK(data.structure.typeName("value") == "double" && data.structure.typeName("alarm.message") == "string");
    CHECK(data.structure.typeName("nope") == "" && data.structure.typeId("value") == "");
    CHECK(data.structure.has("alarm.status") && !data.structure.has("alarm.nope") && !data.structure.has("value.x"));
    CHECK(data.structure.fieldNames().size() == 2 && data.structure.fieldNames("alarm").size() == 3);
    CHECK(data.structure.fieldNames("value").empty() && data.structure.fieldNames("nope").empty());
    CHECK(data.structure.value("alarm.severity").toDouble() == 1 && data.structure.value("nope").empty());
    CHECK(data.structure.toJson().find("\"value\"") != std::string::npos);

    /* Puts: number, text that is a number, text that is not. */
    CHECK(putNow(d, Value(7.0), st) && st.ok);
    CHECK(putNow(d, Value("8.5"), st) && st.ok);
    CHECK(putNow(d, Value(std::vector<double>{ 1, 2 }), st));
    CHECK(d->put(Value(9.0)));   // no callback

    /* Monitor: full, partial, a bad bitset (dropped), alarm-only, then ended by the server. */
    std::mutex m;
    std::vector<Data> got;
    std::shared_ptr<Subscription> sub = d->monitor(kEventValue | kEventAlarm, [&](const Data& x) {
        std::lock_guard<std::mutex> l(m); got.push_back(x); });
    CHECK(waitFor([&]() { std::lock_guard<std::mutex> l(m); return got.size() >= 4; }, 3));
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    {
        std::lock_guard<std::mutex> l(m);
        CHECK(got.size() == 4);
        if(got.size() == 4)
        {
            CHECK(got[0].value.toDouble() == 1.25 && got[1].value.toDouble() == 2.5);
            CHECK(got[2].value.toDouble() == 2.5 && got[2].alarm.severity == 2);
            CHECK(got[3].alarm.severity == 1 && got[3].alarm.status == 4 && got[3].alarm.message == "HIGH");
        }
    }
    sub->cancel();
    sub->cancel();

    /* RPC on a channel that has a value: the server answers with the default result. */
    Structure args = Structure::create("epics:nt/NTURI:1.0");
    args.set("query.x", Value(1.0)).set("query.name", Value("n")).setTypeId("query", "q_t");
    Structure out;
    CHECK(rpcNow(d, args, st, out) && st.ok && out.value("value").toDouble() == 42);
    CHECK(rpcNow(d, Structure(), st, out) && st.ok);    // empty arguments: an empty structure
}

/** @brief Checks: status. */
static void statusTests(Context& ctx)
{
    std::shared_ptr<Channel> w = ctx.channel("pva://WARN"), e = ctx.channel("pva://ERR"), z = ctx.channel("pva://ZERO");
    std::shared_ptr<Channel> g = ctx.channel("pva://GERR"), t = ctx.channel("pva://TRUNC");
    CHECK(waitFor([&]() { return w->connected() && e->connected() && z->connected() && g->connected() && t->connected(); }, 5));
    Status st; Data d;
    CHECK(getNow(w, st, d) && st.ok && st.message == "a warning" && d.value.toDouble() == 3.5);
    CHECK(getNow(e, st, d) && !st.ok && st.message == "an error");
    CHECK(getNow(z, st, d) && st.ok);
    CHECK(getNow(g, st, d) && !st.ok && st.message == "get refused");
    CHECK(getNow(t, st, d) && !st.ok);   // undecodable value
}

/** @brief Checks: channel. */
static void channelTests(Context& ctx)
{
    /* Refused by the server: never connects (searches again). */
    std::shared_ptr<Channel> noch = ctx.channel("pva://NOCH");
    CHECK(waitFor([&]() { return g_server.seen("create NOCH") >= 1; }, 5));
    CHECK(!noch->connected());
    Status st; Data d;
    CHECK(getNow(noch, st, d) && !st.ok);
    CHECK(!noch->put(Value(1.0), [](const Status&) {}));
    Structure out;
    CHECK(rpcNow(noch, Structure::create(), st, out) && !st.ok);

    /* Search answers to ignore. */
    std::shared_ptr<Channel> ign = ctx.channel("pva://IGNORED");
    std::shared_ptr<Channel> zero = ctx.channel("pva://ZEROADDR");
    CHECK(waitFor([&]() { return zero->connected(); }, 5));
    CHECK(!ign->connected() && g_server.seen("create IGNORED") == 0);

    /* Undecodable type in the connect GET: connected, without a type. */
    std::shared_ptr<Channel> bd = ctx.channel("pva://BADDESC");
    CHECK(waitFor([&]() { return bd->connected(); }, 5));
    CHECK(bd->nativeType() == "" && bd->elementCount() == 1);
    /* Undecodable value in the connect GET: searched for again. */
    std::shared_ptr<Channel> bv = ctx.channel("pva://BADDATA");
    CHECK(waitFor([&]() { return g_server.seen("create BADDATA") >= 2; }, 6));

    /* The server destroys the channel: disconnect, then connected again. */
    std::shared_ptr<Channel> k = ctx.channel("pva://KILL");
    /* Shared counters: the channel keeps reconnecting after this function. */
    std::shared_ptr<std::atomic<int> > ups = std::make_shared<std::atomic<int> >(0);
    std::shared_ptr<std::atomic<int> > downs = std::make_shared<std::atomic<int> >(0);
    k->onConnection([ups, downs](bool up) { if(up) ++*ups; else ++*downs; });
    CHECK(waitFor([&]() { return downs->load() >= 1; }, 5));
    CHECK(waitFor([&]() { return ups->load() >= 2; }, 5));

    /* Close: destroy sent; operations fail; closing again is harmless. */
    std::shared_ptr<Channel> c = ctx.channel("pva://CLOSE");
    CHECK(waitFor([&]() { return c->connected(); }, 5));
    std::shared_ptr<Subscription> sub = c->monitor(kEventValue, [](const Data&) {});
    c->close();
    c->close();
    CHECK(!c->connected() && waitFor([&]() { return g_server.seen("destroy CLOSE") >= 1; }, 3));
    CHECK(getNow(c, st, d) && !st.ok);
    sub->cancel();
    /* A channel closed while still searching. */
    std::shared_ptr<Channel> never = ctx.channel("pva://NOSERVER");
    never->close();
}

/** @brief Checks: RPC. */
static void rpcTests(Context& ctx)
{
    std::shared_ptr<Channel> r = ctx.channel("pva://RPC"), bad = ctx.channel("pva://RPCBAD");
    std::shared_ptr<Channel> err = ctx.channel("pva://RPCERR"), nul = ctx.channel("pva://RPCNULL");
    CHECK(waitFor([&]() { return r->connected() && bad->connected() && err->connected() && nul->connected(); }, 5));
    CHECK(r->nativeType() == "" && r->display().enumStrings.empty());
    Structure args = Structure::create();
    args.set("a", Value(1.0)).set("s", Value("x")).set("v", Value(std::vector<double>{ 1, 2 }))
        .set("t", Value(std::vector<std::string>{ "p", "q" })).set("e", Value::enumIndex(1, { "a", "b" }));
    Status st; Structure out;
    CHECK(rpcNow(r, args, st, out) && st.ok && out.value("value").toDouble() == 42);
    CHECK(rpcNow(bad, args, st, out) && !st.ok && out.empty());
    CHECK(rpcNow(err, args, st, out) && !st.ok && st.message == "rpc refused");
    CHECK(rpcNow(nul, args, st, out) && st.ok && out.empty());
    /* A get on a channel without a value. */
    Data d;
    CHECK(getNow(r, st, d));
}

/** @brief Checks: enum. */
static void enumTests(Context& ctx)
{
    std::shared_ptr<Channel> e = ctx.channel("pva://ENUM");
    CHECK(waitFor([&]() { return e->connected(); }, 5));
    CHECK(e->display().enumStrings.size() == 3 && e->nativeType() == "enum_t");
    Status st; Data d;
    CHECK(getNow(e, st, d) && st.ok && d.value.kind() == Value::ENUM && d.value.index() == 1 && d.value.toString() == "On");
    CHECK(d.structure.value("value").kind() == Value::ENUM && d.structure.typeName("value.choices") == "string[]");
    const int before = g_server.seen("cmd 11 sub 0 ENUM");
    CHECK(putNow(e, Value("Fault"), st) && st.ok);   // by name
    CHECK(putNow(e, Value("1"), st) && st.ok);       // by number in text
    CHECK(putNow(e, Value(2), st) && st.ok);         // a number
    CHECK(putNow(e, Value("Bogus"), st) && !st.ok && st.message.find("Bogus") != std::string::npos);
    CHECK(putNow(e, Value("2x"), st) && !st.ok);
    CHECK(g_server.seen("cmd 11 sub 0 ENUM") == before + 3);
    std::mutex m;
    std::vector<Data> got;
    std::shared_ptr<Subscription> sub = e->monitor(kEventValue, [&](const Data& x) { std::lock_guard<std::mutex> l(m); got.push_back(x); });
    CHECK(waitFor([&]() { std::lock_guard<std::mutex> l(m); return !got.empty(); }, 3));
    {
        std::lock_guard<std::mutex> l(m);
        CHECK(!got.empty() && got[0].value.index() == 2);
    }
    sub->cancel();   // before `got` and `m` go out of scope
}

/** @brief Checks: noval. */
static void novalTests(Context& ctx)
{
    std::shared_ptr<Channel> n = ctx.channel("pva://NOVAL");
    CHECK(waitFor([&]() { return n->connected(); }, 5));
    Status st; Data d;
    CHECK(getNow(n, st, d) && st.ok);
    const Structure& s = d.structure;
    CHECK(s.value("x").toDouble() == 2.5 && s.typeName("arr") == "structure[]" && s.arraySize("arr") == 3);
    CHECK(s.value("arr[0].a").toDouble() == 1.0 && s.value("arr[2].name").toString() == "three");
    CHECK(s.value("arr[1].a").empty() && s.value("arr[3].a").empty() && s.value("arr[x].a").empty());
    CHECK(s.value("arr[0").empty() && s.value("arr]0[").empty() && s.value("x[0]").empty());
    CHECK(s.has("arr[0].name") && !s.has("arr[5]") && s.typeId("arr[0]") == "elem_t" && s.typeName("arr[0].a") == "double");
    CHECK(s.fieldNames("arr[2]").size() == 2 && s.arraySize("x") == 0 && s.arraySize("nope") == 0);
    CHECK(s.value("tags").size() == 2 && s.typeName("tags") == "string[]");
    CHECK(s.toJson().find("null") != std::string::npos);
    CHECK(putNow(n, Value(1.0), st) && !st.ok && st.message.find("no writable value") != std::string::npos);

    /* Structure built here: paths through a scalar, empty names. */
    Structure b = Structure::create("t");
    b.set("a.b", Value(1.0));
    b.set("a.b.c", Value(2.0));   // through a scalar: refused or replaced
    b.set("", Value(3.0));
    b.set("a..b", Value(4.0));
    b.setTypeId("a", "a_t").setTypeId("nope.deeper", "x");
    CHECK(b.typeId("a") == "a_t" && b.has("a"));
    Structure empty;
    CHECK(empty.empty() && empty.typeId() == "" && empty.fieldNames().empty() && !empty.has("a"));
    CHECK(empty.typeName("a") == "" && empty.value("a").empty() && empty.arraySize("a") == 0);
}

/** @brief Checks: more. */
static void moreTests(Context& ctx)
{
    Status st; Data d;
    /* PUT INIT refused; a status without its call tree; a GET with an empty bitset. */
    std::shared_ptr<Channel> perr = ctx.channel("pva://PERR"), sttr = ctx.channel("pva://STTRUNC");
    std::shared_ptr<Channel> nob = ctx.channel("pva://NOBITS");
    std::shared_ptr<Channel> fake = ctx.channel("pva://FAKEENUM"), idx = ctx.channel("pva://IDXCH");
    CHECK(waitFor([&]() { return perr->connected() && sttr->connected() && nob->connected() && fake->connected() && idx->connected(); }, 5));
    CHECK(putNow(perr, Value(1.0), st) && !st.ok && st.message == "put refused");
    CHECK(!getNow(sttr, st, d) || !st.ok);   // undecodable status: no answer, or an error at disconnect
    CHECK(getNow(nob, st, d) && st.ok && d.value.empty());
    /* An enum_t without choices: not an enum (crashed the client before
     * 2.18.1); index and choices under another ID: an enum by its members. */
    CHECK(fake->nativeType() == "enum_t");
    CHECK(getNow(fake, st, d) && st.ok && d.value.kind() != Value::ENUM);
    CHECK(putNow(fake, Value(1.0), st) && st.ok);
    CHECK(getNow(idx, st, d) && st.ok && d.value.kind() == Value::ENUM && d.value.toString() == "y");
    CHECK(idx->nativeType() == "structure");
    CHECK(putNow(idx, Value(1.0), st) && !st.ok);

    /* Requests outstanding when the connection drops: each fails once. */
    std::shared_ptr<Channel> g = ctx.channel("pva://drop/G");
    CHECK(waitFor([&]() { return g->connected(); }, 5));
    std::shared_ptr<std::atomic<int> > failed = std::make_shared<std::atomic<int> >(0);
    std::shared_ptr<std::atomic<bool> > down = std::make_shared<std::atomic<bool> >(false);
    g->onConnection([down](bool up) { if(!up) *down = true; });
    g->get([failed](const Status& s, const Data&) { if(!s.ok) ++*failed; });
    CHECK(waitFor([&]() { return g_server.seen("drop exec 10") >= 1; }, 3));
    g->put(Value(1.0), [failed](const Status& s) { if(!s.ok) ++*failed; });
    CHECK(waitFor([&]() { return g_server.seen("drop exec 11") >= 1; }, 3));
    g->rpc(Structure::create(), [failed](const Status& s, const Structure&) { if(!s.ok) ++*failed; });
    CHECK(waitFor([&]() { return failed->load() == 3 && down->load(); }, 5));
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    CHECK(failed->load() == 3);
}

/** @brief Checks: extra. */
static void extraTests(Context& ctx)
{
    Status st; Data d;
    std::shared_ptr<Channel> dup = ctx.channel("pva://DUP"), pbd = ctx.channel("pva://PBADDESC");
    std::shared_ptr<Channel> rx = ctx.channel("pva://RPCEXECERR"), bb = ctx.channel("pva://BADBITS");
    std::shared_ptr<Channel> plain = ctx.channel("pva://PLAIN");
    CHECK(waitFor([&]() { return dup->connected() && pbd->connected() && rx->connected() && bb->connected()
                              && plain->connected(); }, 5));
    CHECK(getNow(dup, st, d) && st.ok);
    CHECK(putNow(pbd, Value(1.0), st) && !st.ok);
    Structure out;
    CHECK(rpcNow(rx, Structure::create(), st, out) && !st.ok && st.message == "rpc failed" && out.empty());
    CHECK(getNow(bb, st, d) && !st.ok);
    /* Requests without callbacks complete quietly. */
    plain->get(GetCallback());
    plain->put(Value(2.0), PutCallback());
    plain->rpc(Structure::create(), RpcCallback());
    CHECK(waitFor([&]() { return g_server.seen("rpc exec PLAIN") >= 1; }, 3));
    CHECK(getNow(plain, st, d) && st.ok);
    /* Structure paths with text after the index. */
    std::shared_ptr<Channel> n = ctx.channel("pva://NOVAL");
    CHECK(waitFor([&]() { return n->connected(); }, 5) && getNow(n, st, d));
    CHECK(d.structure.value("arr[0]x").empty() && d.structure.value("arr[0]].a").empty());
    /* A monitor cancelled while live. */
    std::shared_ptr<Subscription> sub = plain->monitor(kEventValue, [](const Data&) {});
    CHECK(waitFor([&]() { return g_server.seen("monitor start PLAIN") >= 1; }, 3));
    sub->cancel();
    CHECK(waitFor([&]() { return g_server.seen("destroy request") >= 1; }, 3));
    /* Requests without callbacks pending when the connection drops. */
    std::shared_ptr<Channel> g = ctx.channel("pva://drop/Q");
    CHECK(waitFor([&]() { return g->connected(); }, 5));
    g->get(GetCallback());
    g->put(Value(1.0), PutCallback());
    g->rpc(Structure::create(), RpcCallback());
    CHECK(waitFor([&]() { return !g->connected(); }, 5));
}

/** @brief Checks: address. */
static void addressTests()
{
    /* Address list forms: no port (default), a bad port, a broadcast-looking
     * address; channel created before and after; a context with no list. */
    Config c = config();
    c.pvaAddressList.push_back("127.0.0.1");
    c.pvaAddressList.push_back("127.0.0.1:0");
    c.pvaAddressList.push_back("127.0.0.1:99999");
    c.pvaAddressList.push_back("127.0.0.255:1");
    c.pvaAddressList.push_back("");
    Context ctx(c);
    std::shared_ptr<Channel> d = ctx.channel("pva://D");
    CHECK(waitFor([&]() { return d->connected(); }, 5));
    Config none = config();
    none.pvaAddressList.clear();
    Context empty(none);
    std::shared_ptr<Channel> lonely = empty.channel("pva://D");
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    CHECK(!lonely->connected());
}

/** @brief Checks: protocol. */
static void protocolTests()
{
    /* Each misbehaving listener: the circuit goes down, the channel never connects. */
    Context ctx(config(4.0));
    std::shared_ptr<Channel> refuse = ctx.channel("pva://refuse/A"), garbage = ctx.channel("pva://garbage/A");
    std::shared_ptr<Channel> big = ctx.channel("pva://bigend/A"), huge = ctx.channel("pva://huge/A");
    std::shared_ptr<Channel> seg = ctx.channel("pva://segment/A"), silent = ctx.channel("pva://silent/A");
    std::shared_ptr<Channel> cut = ctx.channel("pva://cut/A"), nost = ctx.channel("pva://nostatus/A");
    CHECK(waitFor([&]() { return g_server.seen("validation refuse") >= 1 && g_server.seen("validation garbage") >= 1
                              && g_server.seen("validation bigend") >= 1 && g_server.seen("validation huge") >= 1; }, 5));
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    CHECK(!refuse->connected() && !garbage->connected() && !big->connected() && !huge->connected());
    CHECK(waitFor([&]() { return g_server.seen("validation cut") >= 1 && g_server.seen("validation nostatus") >= 1; }, 5));
    CHECK(!cut->connected() && !nost->connected());
    CHECK(g_server.seen("create refuse/A") == 0);
    CHECK(g_server.seen("accept garbage") >= 1 && g_server.seen("accept huge") >= 1);
    /* Segmented CREATE_CHANNEL reply: reassembled, so the channel connects. */
    CHECK(waitFor([&]() { return seg->connected(); }, 5));
    /* Silent server: probed (at 2 s), then dropped as not responding (4 s);
     * then found again, so accepted a second time. */
    CHECK(waitFor([&]() { return g_server.seen("echo silent") >= 1; }, 5));
    CHECK(waitFor([&]() { return g_server.seen("accept silent") >= 2; }, 8));
    CHECK(!silent->connected());
    ctx.close();
    ctx.close();
}

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    g_server.start();
    {
        Context ctx(config());
        scalarTests(ctx);
        statusTests(ctx);
        channelTests(ctx);
        rpcTests(ctx);
        enumTests(ctx);
        novalTests(ctx);
        moreTests(ctx);
        extraTests(ctx);
    }
    addressTests();
    protocolTests();
    g_server.shutdownAll();
    if(g_failures)
    {
        for(std::map<std::string, int>::const_iterator it = g_server.counters.begin(); it != g_server.counters.end(); ++it)
            if(it->first.compare(0, 7, "search ") != 0) std::printf("  server saw %-40s %d\n", it->first.c_str(), it->second);
        std::printf("ClientPVAHostileTest: FAIL (%d of %d checks)\n", g_failures, g_checks);
        return 1;
    }
    std::printf("ClientPVAHostileTest: PASS (%d checks: a scripted misbehaving server - refused, garbage, big-endian, "
                "oversized, segmented and silent connections; ignored search replies; error and warning statuses; "
                "undecodable types and values; enum puts; structure arrays; RPC; server-ended monitors)\n", g_checks);
    return 0;
}
