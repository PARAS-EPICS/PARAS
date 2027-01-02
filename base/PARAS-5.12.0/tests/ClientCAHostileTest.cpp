// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ClientCAHostileTest.cpp
 * @brief ClientCAHostileTest: the Channel Access client (Client/ClientCA.cpp)
 *        against a scripted fake CA server in this process, so that the
 *        client's error and edge paths run (MC/DC): replies a real server does
 *        not send.
 *
 * The fake server answers UDP searches (with its own address or "use the
 * sender", after a VERSION, and with replies to ignore: an unknown channel
 * ID, a truncated datagram) and runs TCP listeners:
 *   main     channel scenarios chosen by name (below)
 *   close    closes each connection at once
 *   silent   accepts, never answers (connection timeout)
 * Channel scenarios on `main`:
 *   D        double: get, put with and without callback, monitor (good, error
 *            status, undecodable, unknown subscription, extended header,
 *            alarm condition out of range), cancel confirmation
 *   GETFAIL / BADDBR    get answered with an error / an undecodable payload
 *   METAFAIL the connect read fails: connected, without metadata
 *   PUTFAIL  put answered with an error
 *   ERRMSG   get and put answered with CMD_ERROR, message without NUL
 *   NOCH     CREATE_CH_FAIL;  KILL  SERVER_DISCONN after connecting
 *   RO       read-only access rights;  ENUM, STR, ODD (native type 9)
 * The server also sends messages for unknown channels and requests, short
 * ERROR payloads and unknown commands.
 */
#include "ParasClient.h"
#include "CADbr.h"
#include "CAProtocol.h"
#include "CAWire.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace paras::client;
using namespace paras::ca;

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

static std::vector<uint8_t> msg(uint16_t cmd, uint16_t type, uint32_t count, uint32_t p1, uint32_t p2,
                                const std::vector<uint8_t>& payload = std::vector<uint8_t>())
{
    Header h;
    h.command = cmd;
    h.payloadSize = static_cast<uint32_t>(payload.size());
    h.dataType = type;
    h.dataCount = count;
    h.parameter1 = p1;
    h.parameter2 = p2;
    uint8_t head[24];
    const std::size_t n = encodeHeader(h, kMinorVersion, head);
    std::vector<uint8_t> out(head, head + n);
    out.insert(out.end(), payload.begin(), payload.end());
    return out;
}

/** @brief A DBR payload of `type` for `src`, padded as on the wire. */
static std::vector<uint8_t> dbr(uint16_t type, const DbrSource& src, uint32_t count)
{
    std::vector<uint8_t> out(pad8(dbrPayloadSize(type, count)), 0);
    encodeDbr(type, src, count, out.data());
    return out;
}

/**
 * @brief A socket of `type` bound to a free local port (returned in `port`).
 */
static int bindLocal(int type, uint16_t& port)
{
    const int fd = ::socket(AF_INET, type, 0);
    int one = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    sockaddr_in a = sockaddr_in();
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    ::bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof a);
    if(type == SOCK_STREAM)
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

/** @brief Send the whole buffer on socket `fd`. */
static void sendAll(int fd, const std::vector<uint8_t>& b)
{
    ::send(fd, b.data(), b.size(), MSG_NOSIGNAL);
}

/**
 * @brief How a fake server port behaves: normal, closing at once, silent,
 *        dropping the connection, or cutting a reply.
 */
enum Mode { MAIN, CLOSE, SILENT, DROP, CUT, NMODES };
static const char* kModeNames[NMODES] = { "main", "close", "silent", "drop", "cut" };

/**
 * @brief A fake CA server that misbehaves on purpose, one TCP port per Mode.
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
    std::map<std::string, int> counters;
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
            listenFd[i] = bindLocal(SOCK_STREAM, tcpPort[i]);
        udpFd = bindLocal(SOCK_DGRAM, udpPort);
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
        uint8_t buf[4096];
        while(!stop)
        {
            sockaddr_in from = sockaddr_in();
            socklen_t len = sizeof from;
            const ssize_t n = ::recvfrom(udpFd, buf, sizeof buf, 0, reinterpret_cast<sockaddr*>(&from), &len);
            if(n <= 0)
                continue;
            std::size_t at = 0;
            while(at + 16 <= static_cast<std::size_t>(n))
            {
                Header h;
                const int used = decodeHeader(buf + at, n - at, h, kMinorVersion, 4096, false);
                if(used <= 0)
                    break;
                if(h.command == CMD_SEARCH)
                {
                    const std::string name(reinterpret_cast<const char*>(buf + at + used),
                                           strnlen(reinterpret_cast<const char*>(buf + at + used), h.payloadSize));
                    count("search " + name);
                    reply(from, h.parameter1, name);
                }
                at += used + h.payloadSize;
            }
        }
    }

    void sendTo(const sockaddr_in& to, const std::vector<uint8_t>& d, std::size_t n = 0)
    {
        ::sendto(udpFd, d.data(), n ? n : d.size(), 0, reinterpret_cast<const sockaddr*>(&to), sizeof to);
    }

    /** @brief Answer a search for `name` (client id `cid`) to `from`. */
    void reply(const sockaddr_in& from, uint32_t cid, const std::string& name)
    {
        std::vector<uint8_t> minor(8, 0);
        minor[1] = static_cast<uint8_t>(kMinorVersion);
        if(name == "NOSERVER")
            return;
        if(name == "IGNORED")
        {
            sendTo(from, msg(CMD_SEARCH, tcpPort[MAIN], 0, 0xFFFFFFFFu, cid + 5000, minor));   // unknown cid
            std::vector<uint8_t> d = msg(CMD_SEARCH, tcpPort[MAIN], 0, 0xFFFFFFFFu, cid, minor);
            sendTo(from, d, 20);                                                                 // truncated
            return;
        }
        /* A VERSION first, then the answer: "use the sender's address", or the
         * address itself (127.0.0.1) for names ending in "@ip". */
        std::vector<uint8_t> d = msg(CMD_VERSION, 0, kMinorVersion, 0, 0);
        const bool explicitIp = name.size() > 3 && name.compare(name.size() - 3, 3, "@ip") == 0;
        const std::vector<uint8_t> s = msg(CMD_SEARCH, tcpPort[modeOf(name)], 0,
                                           explicitIp ? 0x7F000001u : 0xFFFFFFFFu, cid, minor);
        d.insert(d.end(), s.begin(), s.end());
        sendTo(from, d);
        if(name == "D")
            sendTo(from, s);   // a second answer: the channel is no longer searching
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

/** @brief A channel the fake server knows: name, id and native type. */
struct Chan
{
    std::string name;
    uint32_t cid;
    uint16_t native;
    uint32_t count;
    int reads;
};

/** @brief The DBR source of channel `c` with `value`. */
static DbrSource sourceFor(const Chan& c, double value)
{
    DbrSource s;
    s.nativeType = c.native < 7 ? c.native : static_cast<uint16_t>(DBR_DOUBLE);
    s.status = 4;      // HIGH
    s.severity = 1;
    s.secPastEpoch = 1000;
    s.nsec = 5;
    s.units = "mm";
    s.precision = 3;
    s.upperDisplay = 10;
    s.lowerDisplay = -10;
    if(s.nativeType == DBR_STRING)
        s.strings.assign(1, "text");
    else
        s.numbers.assign(c.count ? c.count : 1, value);
    if(s.nativeType == DBR_ENUM)
    {
        s.enumStrings = { "Off", "On", "Fault" };
        s.numbers.assign(1, 1);
    }
    return s;
}

/** @brief Serve one client connection as `mode` says. */
void Server::serve(int fd, Mode mode)
{
    if(mode == CLOSE)
        return;
    std::map<uint32_t, Chan> bySid;
    uint32_t nextSid = 500;
    for(;;)
    {
        uint8_t head[24];
        if(!readAll(fd, head, 16))
            return;
        Header h;
        int used = decodeHeader(head, 16, h, kMinorVersion, 0x7FFFFFFF, false);
        if(used == DECODE_NEED_MORE)
        {
            if(!readAll(fd, head + 16, 8))
                return;
            used = decodeHeader(head, 24, h, kMinorVersion, 0x7FFFFFFF, false);
        }
        if(used <= 0)
            return;
        std::vector<uint8_t> p(h.payloadSize);
        if(h.payloadSize && !readAll(fd, p.data(), p.size()))
            return;
        count("cmd " + std::to_string(h.command));
        if(mode == SILENT)
            continue;
        switch(h.command)
        {
        case CMD_CLIENT_NAME:
        {
            if(mode == CUT)
            {
                /* A header announcing 64 bytes, 8 of them, then the end. */
                std::vector<uint8_t> m = msg(CMD_ECHO, 0, 0, 0, 0, std::vector<uint8_t>(64, 0));
                ::send(fd, m.data(), 24, MSG_NOSIGNAL);
                ::shutdown(fd, SHUT_RDWR);
                return;
            }
            if(mode == DROP)
                break;
            sendAll(fd, msg(CMD_EVENT_ADD, DBR_DOUBLE, 0, ECA_NORMAL, 55555));   // cancel confirmation, unknown
            /* After the greeting: messages for things the client does not know. */
            sendAll(fd, msg(CMD_ACCESS_RIGHTS, 0, 0, 99999, 3));
            sendAll(fd, msg(CMD_CREATE_CHAN, DBR_DOUBLE, 1, 99999, 1));
            sendAll(fd, msg(CMD_SERVER_DISCONN, 0, 0, 99999, 0));
            sendAll(fd, msg(CMD_READ_NOTIFY, DBR_DOUBLE, 1, ECA_NORMAL, 77777, std::vector<uint8_t>(8, 0)));
            sendAll(fd, msg(CMD_EVENT_ADD, DBR_DOUBLE, 1, ECA_NORMAL, 77777, std::vector<uint8_t>(8, 0)));
            sendAll(fd, msg(CMD_ERROR, 0, 0, 0, ECA_GETFAIL, std::vector<uint8_t>(8, 0)));          // short
            sendAll(fd, msg(CMD_ERROR, 0, 0, 0, ECA_GETFAIL, msg(CMD_READ_NOTIFY, 0, 0, 0, 88888)));  // unknown ioid
            sendAll(fd, msg(CMD_ECHO, 0, 0, 0, 0));
            sendAll(fd, msg(CMD_VERSION, 0, kMinorVersion, 0, 0));
            sendAll(fd, msg(200, 0, 0, 0, 0));                                                       // unknown
            /* An extended (24-byte) header: a large event for no subscription. */
            sendAll(fd, msg(CMD_EVENT_ADD, DBR_CHAR, 70000, ECA_NORMAL, 66666, std::vector<uint8_t>(70000, 0)));
            break;
        }
        case CMD_CREATE_CHAN:
        {
            const std::string name(reinterpret_cast<const char*>(p.data()), strnlen(reinterpret_cast<const char*>(p.data()), p.size()));
            std::string base = name.substr(name.find('/') == std::string::npos ? 0 : name.find('/') + 1);
            if(base.size() > 3 && base.compare(base.size() - 3, 3, "@ip") == 0)
                base = base.substr(0, base.size() - 3);
            count("create " + base);
            const uint32_t cid = h.parameter1;
            if(base == "NOCH")
            {
                sendAll(fd, msg(CMD_CREATE_CH_FAIL, 0, 0, cid, 0));
                break;
            }
            Chan c;
            c.name = base;
            c.cid = cid;
            c.native = base == "ENUM" ? DBR_ENUM : base == "STR" ? DBR_STRING : base == "ODD" ? 9 : DBR_DOUBLE;
            c.count = base == "ARR" ? 4 : 1;
            c.reads = 0;
            const uint32_t sid = nextSid++;
            bySid[sid] = c;
            sendAll(fd, msg(CMD_ACCESS_RIGHTS, 0, 0, cid, base == "RO" ? 1 : 3));
            sendAll(fd, msg(CMD_CREATE_CHAN, c.native, c.count, cid, sid));
            if(base == "KILL")
            {
                std::thread([this, fd, cid]() {
                    std::this_thread::sleep_for(std::chrono::milliseconds(300));
                    sendAll(fd, msg(CMD_SERVER_DISCONN, 0, 0, cid, 0));
                }).detach();
            }
            break;
        }
        case CMD_READ_NOTIFY:
        {
            if(bySid.find(h.parameter1) == bySid.end())
                break;
            if(mode == DROP && bySid[h.parameter1].reads++ > 0)
            {
                count("drop read");
                if(seen("drop write") >= 1) { ::shutdown(fd, SHUT_RDWR); return; }
                break;
            }
            Chan& c = bySid[h.parameter1];
            const bool meta = c.reads++ == 0;
            const uint32_t n = h.dataCount ? h.dataCount : c.count;
            if(meta && c.name == "METAFAIL")
            {
                sendAll(fd, msg(CMD_READ_NOTIFY, h.dataType, n, ECA_GETFAIL, h.parameter2));
                break;
            }
            if(!meta && c.name == "GETFAIL")
            {
                sendAll(fd, msg(CMD_READ_NOTIFY, h.dataType, n, ECA_GETFAIL, h.parameter2));
                break;
            }
            if(!meta && c.name == "BADDBR")
            {
                sendAll(fd, msg(CMD_READ_NOTIFY, h.dataType, 1000, ECA_NORMAL, h.parameter2, std::vector<uint8_t>(8, 0)));
                break;
            }
            if(!meta && c.name == "ERRMSG")
            {
                std::vector<uint8_t> e = msg(CMD_READ_NOTIFY, h.dataType, n, h.parameter1, h.parameter2);
                const std::string text = "no such thing!!!";   // 16 bytes, no NUL
                e.insert(e.end(), text.begin(), text.end());
                sendAll(fd, msg(CMD_ERROR, 0, 0, 0, ECA_GETFAIL, e));
                break;
            }
            DbrSource s = sourceFor(c, 3.5);
            if(c.name == "WEIRDSTAT")
                s.status = 40;
            sendAll(fd, msg(CMD_READ_NOTIFY, h.dataType, n, ECA_NORMAL, h.parameter2, dbr(h.dataType, s, n)));
            break;
        }
        case CMD_WRITE_NOTIFY:
        {
            if(bySid.find(h.parameter1) == bySid.end())
                break;
            if(mode == DROP)
            {
                count("drop write");
                if(seen("drop read") >= 1) { ::shutdown(fd, SHUT_RDWR); return; }
                break;
            }
            Chan& c = bySid[h.parameter1];
            count("put " + c.name);
            if(c.name == "ERRMSG")
            {
                std::vector<uint8_t> e = msg(CMD_WRITE_NOTIFY, h.dataType, h.dataCount, h.parameter1, h.parameter2);
                const std::string text = "refused";
                e.insert(e.end(), text.begin(), text.end());
                e.push_back(0);
                sendAll(fd, msg(CMD_ERROR, 0, 0, 0, ECA_PUTFAIL, e));
                break;
            }
            const uint32_t eca = c.name == "PUTFAIL" ? ECA_PUTFAIL : c.name == "RO" ? ECA_NOWTACCESS : ECA_NORMAL;
            sendAll(fd, msg(CMD_WRITE_NOTIFY, h.dataType, h.dataCount, eca, h.parameter2));
            break;
        }
        case CMD_WRITE:
        {
            if(bySid.find(h.parameter1) != bySid.end())
                count("write " + bySid[h.parameter1].name);
            break;
        }
        case CMD_EVENT_ADD:
        {
            if(bySid.find(h.parameter1) == bySid.end())
                break;
            Chan c = bySid[h.parameter1];
            const uint32_t subid = h.parameter2;
            const uint16_t type = h.dataType;
            count("event add " + c.name);
            std::thread([this, fd, c, subid, type]() {
                std::this_thread::sleep_for(std::chrono::milliseconds(30));
                const uint32_t n = c.count;
                DbrSource s = sourceFor(c, 1.25);
                sendAll(fd, msg(CMD_EVENT_ADD, type, n, ECA_NORMAL, subid, dbr(type, s, n)));
                sendAll(fd, msg(CMD_EVENT_ADD, type, n, ECA_GETFAIL, subid, dbr(type, s, n)));        // error status
                sendAll(fd, msg(CMD_EVENT_ADD, type, 1000, ECA_NORMAL, subid, std::vector<uint8_t>(8, 0)));  // undecodable
                s.status = 40;                                                                         // no such condition
                s.numbers.assign(n, 2.5);
                sendAll(fd, msg(CMD_EVENT_ADD, type, n, ECA_NORMAL, subid, dbr(type, s, n)));
            }).detach();
            break;
        }
        case CMD_EVENT_CANCEL:
            count("event cancel");
            sendAll(fd, msg(CMD_EVENT_ADD, h.dataType, 0, h.parameter1, h.parameter2));   // confirmation
            break;
        case CMD_CLEAR_CHANNEL:
            if(bySid.find(h.parameter1) != bySid.end())
                count("clear " + bySid[h.parameter1].name);
            sendAll(fd, msg(CMD_CLEAR_CHANNEL, 0, 0, h.parameter1, h.parameter2));
            break;
        case CMD_ECHO:
            sendAll(fd, msg(CMD_ECHO, 0, 0, 0, 0));
            break;
        default:
            break;
        }
    }
}

// ---------------------------------------------------------------------------

static Server g_server;

static Config config(double timeout = 30.0)
{
    Config c;
    c.caAddressList.assign(1, "127.0.0.1:" + std::to_string(g_server.udpPort));
    c.caAutoAddressList = false;
    c.pvaAddressList.clear();
    c.pvaAutoAddressList = false;
    c.defaultProvider = "ca";
    c.connectionTimeout = timeout;
    c.caMaxSearchPeriod = 0.5;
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

/** @brief Checks: main. */
static void mainTests(Context& ctx)
{
    std::shared_ptr<Channel> d = ctx.channel("ca://D");
    CHECK(waitFor([&]() { return d->connected(); }, 5));
    CHECK(d->protocol() == "ca" && d->nativeType() == "DBF_DOUBLE" && d->elementCount() == 1 && d->writable());
    CHECK(d->display().units == "mm" && d->display().precision == 3);
    Status st; Data data;
    CHECK(getNow(d, st, data) && st.ok && data.value.toDouble() == 3.5);
    CHECK(data.alarm.severity == 1 && data.alarm.message == "HIGH" && data.time.secondsPastEpoch > 631152000);
    CHECK(putNow(d, Value(7.0), st) && st.ok);
    CHECK(putNow(d, Value("8"), st) && st.ok);
    CHECK(putNow(d, Value::enumIndex(1), st) && st.ok);
    CHECK(d->put(Value(9.0)));                                    // fire and forget
    CHECK(waitFor([&]() { return g_server.seen("write D") >= 1; }, 3));
    CHECK(!d->put(Value()));                                      // nothing to write

    /* Monitor: good, error status (dropped), undecodable (dropped), condition 40. */
    std::mutex m;
    std::vector<Data> got;
    std::shared_ptr<Subscription> sub = d->monitor(kEventValue | kEventAlarm, [&](const Data& x) {
        std::lock_guard<std::mutex> l(m); got.push_back(x); });
    CHECK(waitFor([&]() { std::lock_guard<std::mutex> l(m); return got.size() >= 2; }, 3));
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    {
        std::lock_guard<std::mutex> l(m);
        CHECK(got.size() == 2);
        if(got.size() == 2)
        {
            CHECK(got[0].value.toDouble() == 1.25 && got[0].alarm.message == "HIGH");
            CHECK(got[1].value.toDouble() == 2.5 && got[1].alarm.message == "UNKNOWN");
        }
    }
    sub->cancel();
    CHECK(waitFor([&]() { return g_server.seen("event cancel") >= 1; }, 3));
    sub->cancel();
    std::shared_ptr<Subscription> noCallback = d->monitor(kEventValue, MonitorCallback());

    /* Read-only, string, enum, odd native type, array. */
    std::shared_ptr<Channel> ro = ctx.channel("ca://RO"), str = ctx.channel("ca://STR"), en = ctx.channel("ca://ENUM");
    std::shared_ptr<Channel> odd = ctx.channel("ca://ODD"), arr = ctx.channel("ca://ARR"), ip = ctx.channel("ca://IP@ip");
    CHECK(waitFor([&]() { return ro->connected() && str->connected() && en->connected() && odd->connected()
                              && arr->connected() && ip->connected(); }, 5));
    CHECK(!ro->writable() && putNow(ro, Value(1.0), st) && !st.ok);
    CHECK(str->nativeType() == "DBF_STRING" && getNow(str, st, data) && st.ok && data.value.toString() == "text");
    CHECK(putNow(str, Value("hello"), st) && st.ok);
    CHECK(en->nativeType() == "DBF_ENUM" && en->display().enumStrings.size() == 3);
    CHECK(getNow(en, st, data) && st.ok && data.value.kind() == Value::ENUM && data.value.toString() == "On");
    CHECK(putNow(en, Value("Fault"), st) && st.ok);
    CHECK(odd->nativeType() == "DBF_DOUBLE");
    CHECK(arr->elementCount() == 4 && getNow(arr, st, data) && data.value.size() == 4);
    CHECK(putNow(arr, Value(std::vector<double>{ 1, 2, 3, 4 }), st) && st.ok);
    CHECK(putNow(arr, Value(std::vector<std::string>{ "1", "2" }), st) && st.ok);
}

/** @brief Checks: error. */
static void errorTests(Context& ctx)
{
    std::shared_ptr<Channel> gf = ctx.channel("ca://GETFAIL"), bd = ctx.channel("ca://BADDBR");
    std::shared_ptr<Channel> mf = ctx.channel("ca://METAFAIL"), pf = ctx.channel("ca://PUTFAIL");
    std::shared_ptr<Channel> em = ctx.channel("ca://ERRMSG"), ws = ctx.channel("ca://WEIRDSTAT");
    CHECK(waitFor([&]() { return gf->connected() && bd->connected() && mf->connected() && pf->connected()
                              && em->connected() && ws->connected(); }, 5));
    Status st; Data d;
    CHECK(getNow(gf, st, d) && !st.ok);
    CHECK(getNow(bd, st, d) && !st.ok);
    CHECK(mf->display().units.empty() && getNow(mf, st, d) && st.ok);
    CHECK(putNow(pf, Value(1.0), st) && !st.ok && st.code == static_cast<int>(ECA_PUTFAIL));
    CHECK(getNow(em, st, d) && !st.ok && st.message == "no such thing!!!");
    CHECK(putNow(em, Value(1.0), st) && !st.ok && st.message == "refused");
    CHECK(getNow(ws, st, d) && st.ok && d.alarm.message == "UNKNOWN");
}

/** @brief Checks: channel. */
static void channelTests(Context& ctx)
{
    Status st; Data d;
    std::shared_ptr<Channel> noch = ctx.channel("ca://NOCH");
    CHECK(waitFor([&]() { return g_server.seen("create NOCH") >= 1; }, 5));
    CHECK(!noch->connected() && noch->nativeType() == "" && !noch->writable());
    CHECK(getNow(noch, st, d) && !st.ok);
    CHECK(!noch->put(Value(1.0), [](const Status&) {}));
    noch->get(GetCallback());

    std::shared_ptr<Channel> ign = ctx.channel("ca://IGNORED");
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    CHECK(!ign->connected() && g_server.seen("create IGNORED") == 0);

    std::shared_ptr<Channel> k = ctx.channel("ca://KILL");
    /* Shared counters: the channel keeps reconnecting after this function. */
    std::shared_ptr<std::atomic<int> > ups = std::make_shared<std::atomic<int> >(0);
    std::shared_ptr<std::atomic<int> > downs = std::make_shared<std::atomic<int> >(0);
    k->onConnection([ups, downs](bool up) { if(up) ++*ups; else ++*downs; });
    std::shared_ptr<Subscription> ks = k->monitor(kEventValue, [](const Data&) {});
    CHECK(waitFor([&]() { return downs->load() >= 1; }, 5));
    CHECK(waitFor([&]() { return ups->load() >= 2; }, 5));
    CHECK(waitFor([&]() { return g_server.seen("event add KILL") >= 2; }, 5));   // re-subscribed
    ks->cancel();

    std::shared_ptr<Channel> c = ctx.channel("ca://CLOSE");
    CHECK(waitFor([&]() { return c->connected(); }, 5));
    c->close();
    c->close();
    CHECK(!c->connected() && waitFor([&]() { return g_server.seen("clear CLOSE") >= 1; }, 3));
    CHECK(getNow(c, st, d) && !st.ok);
    std::shared_ptr<Channel> never = ctx.channel("ca://NOSERVER");
    never->close();
}

/** @brief Checks: extra. */
static void extraTests(Context& ctx)
{
    Status st; Data d;
    std::shared_ptr<Channel> plain = ctx.channel("ca://PLAIN");
    CHECK(waitFor([&]() { return plain->connected(); }, 5));
    /* Requests without callbacks. */
    plain->get(GetCallback());
    CHECK(plain->put(Value(3.0), PutCallback()));
    CHECK(waitFor([&]() { return g_server.seen("write PLAIN") >= 1; }, 3));   // no callback: WRITE, as EPICS
    CHECK(getNow(plain, st, d) && st.ok);
    /* A monitor cancelled while connected, one cancelled while searching. */
    std::shared_ptr<Subscription> live = plain->monitor(kEventValue, [](const Data&) {});
    CHECK(waitFor([&]() { return g_server.seen("event add PLAIN") >= 1; }, 3));
    live->cancel();
    std::shared_ptr<Channel> away = ctx.channel("ca://NOSERVER");
    std::shared_ptr<Subscription> early = away->monitor(kEventValue, [](const Data&) {});
    early->cancel();
    /* Requests outstanding when the connection drops: callbacks fail once;
     * requests without callbacks are dropped quietly. */
    std::shared_ptr<Channel> g = ctx.channel("ca://drop/Q");
    CHECK(waitFor([&]() { return g->connected(); }, 5));
    std::shared_ptr<std::atomic<int> > failed = std::make_shared<std::atomic<int> >(0);
    g->get([failed](const Status& s, const Data&) { if(!s.ok) ++*failed; });
    g->get(GetCallback());
    CHECK(waitFor([&]() { return g_server.seen("drop read") >= 1; }, 3));
    g->put(Value(1.0), [failed](const Status& s) { if(!s.ok) ++*failed; });
    g->put(Value(2.0), PutCallback());
    CHECK(waitFor([&]() { return failed->load() == 2; }, 5));
    /* A payload cut short: the circuit closes. */
    std::shared_ptr<Channel> cut = ctx.channel("ca://cut/A");
    CHECK(waitFor([&]() { return g_server.seen("accept cut") >= 1; }, 5));
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    CHECK(!cut->connected());
}

/** @brief Checks: connection. */
static void connectionTests()
{
    /* A server that closes each connection; one that never answers (timeout 2 s). */
    Context ctx(config(2.0));
    std::shared_ptr<Channel> cl = ctx.channel("ca://close/A"), si = ctx.channel("ca://silent/A");
    CHECK(waitFor([&]() { return g_server.seen("accept close") >= 2; }, 6));
    CHECK(waitFor([&]() { return g_server.seen("accept silent") >= 2; }, 8));
    CHECK(!cl->connected() && !si->connected());
    /* Address list: no port, a bad port, empty. */
    Config c = config();
    c.caAddressList.push_back("127.0.0.1");
    c.caAddressList.push_back("127.0.0.1:0");
    c.caAddressList.push_back("127.0.0.1:99999");
    c.caAddressList.push_back("");
    Context other(c);
    std::shared_ptr<Channel> d = other.channel("ca://D");
    CHECK(waitFor([&]() { return d->connected(); }, 5));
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
        mainTests(ctx);
        errorTests(ctx);
        channelTests(ctx);
        extraTests(ctx);
    }
    connectionTests();
    g_server.shutdownAll();
    if(g_failures)
    {
        for(std::map<std::string, int>::const_iterator it = g_server.counters.begin(); it != g_server.counters.end(); ++it)
            if(it->first.compare(0, 7, "search ") != 0)
                std::printf("  server saw %-30s %d\n", it->first.c_str(), it->second);
        std::printf("ClientCAHostileTest: FAIL (%d of %d checks)\n", g_failures, g_checks);
        return 1;
    }
    std::printf("ClientCAHostileTest: PASS (%d checks: a scripted misbehaving CA server - closed and silent "
                "connections, ignored search replies, failed and undecodable reads, put errors, ERROR messages "
                "without NUL, server disconnects, access rights, enum/string/array channels, monitor errors, "
                "extended headers)\n", g_checks);
    return 0;
}
