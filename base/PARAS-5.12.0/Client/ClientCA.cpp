// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ClientCA.cpp
 * @brief PARAS client core: the Channel Access provider (CA 4.13, as libca).
 *
 *   search      UDP datagrams (VERSION + SEARCH ... DONT_REPLY) to every address
 *               of the address list; per channel an immediate first search,
 *               then every 30 ms doubling to caMaxSearchPeriod.
 *   circuits    one TCP circuit per server (address:port), shared by its
 *               channels: VERSION, HOST_NAME, CLIENT_NAME, then CREATE_CHAN.
 *   connect     CREATE_CHAN reply (sid, native type, count) and
 *               ACCESS_RIGHTS, then a READ_NOTIFY of DBR_CTRL_\<native> for the
 *               metadata; the channel is connected when that arrives, and
 *               its monitors are (re)established.
 *   requests    get = READ_NOTIFY DBR_TIME_\<native> (count 0: the server's
 *               current size); put = WRITE_NOTIFY (callback) or WRITE;
 *               monitor = EVENT_ADD DBR_TIME_\<native>.
 *   liveness    ECHO after 15 s without traffic; a circuit silent for
 *               connectionTimeout is dropped. A dropped circuit puts its
 *               channels back to searching; they reconnect by themselves.
 *
 * One context mutex guards all state; sends use the circuit's own mutex;
 * callbacks are called with no lock held.
 */

#include "ParasClient.h"
#include "ClientInternal.h"

#include "CADbr.h"
#include "CAProtocol.h"
#include "CAWire.h"
#include "OSALMutex.h"
#include "OSALSocket.h"
#include "OSALTask.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <map>
#include <sstream>

namespace {
/**
 * @brief Length of a string in a fixed field (strnlen is POSIX, not in strict
 *        C++11 newlib).
 */
std::size_t boundedLength(const char* s, std::size_t max)
{
    std::size_t n = 0;
    while(n < max && s[n] != '\0')
        ++n;
    return n;
}
} // namespace

namespace paras {
namespace client {

using namespace paras::ca;
namespace osal = pva::osal;

namespace {

const char* const kConditions[] = {
    "NO_ALARM", "READ", "WRITE", "HIHI", "HIGH", "LOLO", "LOW", "STATE",
    "COS", "COMM", "TIMEOUT", "HWLIMIT", "CALC", "SCAN", "LINK", "SOFT",
    "BAD_SUB", "UDF", "DISABLE", "SIMM", "READ_ACCESS", "WRITE_ACCESS" };
const char* const kTypeNames[] = {
    "DBF_STRING", "DBF_SHORT", "DBF_FLOAT", "DBF_ENUM", "DBF_CHAR", "DBF_LONG", "DBF_DOUBLE" };

/** @brief Monotonic time in seconds. */
double now()
{
    return std::chrono::duration<double>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

/** @brief A CA header with every field given. */
Header makeHeader(uint16_t cmd, uint32_t payload, uint16_t type, uint32_t count,
                  uint32_t p1, uint32_t p2)
{
    Header h;
    h.command = cmd;
    h.payloadSize = payload;
    h.dataType = type;
    h.dataCount = count;
    h.parameter1 = p1;
    h.parameter2 = p2;
    h.extended = false;
    return h;
}

/**
 * @brief `text` with a terminating NUL, padded to 8 bytes; `size` gets the
 *        padded size.
 */
std::string paddedText(const std::string& text, uint32_t& size)
{
    size = pad8(static_cast<uint32_t>(text.size()) + 1);
    std::string out(text);
    out.resize(size, '\0');
    return out;
}

/** @brief An IPv4 address (host order) as dotted text. */
std::string ipText(uint32_t ip)
{
    char buf[20];
    std::snprintf(buf, sizeof buf, "%u.%u.%u.%u", (ip >> 24) & 255, (ip >> 16) & 255,
                  (ip >> 8) & 255, ip & 255);
    return buf;
}

} // namespace

struct CAChannel;
struct Circuit;

// ===========================================================================
// Context state
// ===========================================================================

/**
 * @brief The Channel Access side of a Context: the search task and socket, the
 *        channels and the circuits (TCP connections to servers).
 */
struct Context::Impl : std::enable_shared_from_this<Context::Impl>
{
    /**
     * @brief A request waiting for its reply: metadata, get or put, and the
     *        callback.
     */
    struct Pending
    {
        /** @brief What the request is. */
        enum Kind { META, GET, PUT } kind;
        uint32_t cid;
        GetCallback get;
        PutCallback put;
    };

    Config config;
    osal::IMutex* mutex;
    osal::IUdpSocket* udp;
    osal::ITask* searchTask;
    std::atomic<bool> running;
    uint32_t nextCid, nextIoid, nextSubid;
    std::map<uint32_t, std::shared_ptr<CAChannel> > channels;     ///< by cid
    std::map<std::string, std::shared_ptr<Circuit> > circuits;     ///< "address:port"
    std::vector<std::shared_ptr<Circuit> > deadCircuits;          ///< to join
    std::map<uint32_t, Pending> pending;                          ///< by ioid
    std::map<uint32_t, uint32_t> subscriptionChannel;             ///< subid -> cid
    std::vector<std::pair<std::string, uint16_t> > searchTargets;

    explicit Impl(const Config& c);
    ~Impl();
    void start();
    void stop();

    void searchLoop();
    void sendSearches(const std::vector<std::shared_ptr<CAChannel> >& due);
    void onDatagram(const uint8_t* data, int len, const char* from);

    std::shared_ptr<Circuit> circuitFor(const std::string& address, uint16_t port);
    void circuitReady(Circuit* circuit);
    void circuitDown(Circuit* circuit);
    void onMessage(Circuit* circuit, const Header& h, const uint8_t* payload);

    /** @brief Under `mutex`. */
    void sendCreate(CAChannel& ch);
    void subscribeAll(CAChannel& ch);
    void backToSearching(CAChannel& ch, std::vector<std::function<void()> >& calls);
};

// ===========================================================================
// Circuit: one TCP connection to one server
// ===========================================================================

/**
 * @brief One TCP connection to a CA server, shared by every channel on that
 *        server; its own receive task.
 */
struct Circuit : std::enable_shared_from_this<Circuit>
{
    std::weak_ptr<Context::Impl> ctx;
    std::string address;
    uint16_t port;
    osal::ITcpSocket* socket;
    osal::IMutex* sendMutex;
    osal::ITask* task;
    std::atomic<bool> stopping;
    std::atomic<bool> ready;      ///< handshake sent; channels may be created
    double lastReceive;
    bool echoSent;

    /** @brief A circuit to address `a`, port `p` (connected by start()). */
    Circuit(const std::shared_ptr<Context::Impl>& c, const std::string& a, uint16_t p)
        : ctx(c), address(a), port(p), socket(osal::createTcpSocket()),
          sendMutex(osal::createMutex()), task(0), stopping(false), ready(false),
          lastReceive(now()), echoSent(false)
    {
    }

    /** @brief Closes the socket and joins the task. */
    ~Circuit()
    {
        delete task;
        if(socket != 0)
            socket->close();
        delete socket;
        delete sendMutex;
    }

    bool send(const Header& h, const uint8_t* payload = 0, std::size_t len = 0)
    {
        uint8_t head[kExtendedHeaderSize];
        const std::size_t n = encodeHeader(h, kMinorVersion, head);
        osal::LockGuard lock(*sendMutex);
        if(socket == 0 || socket->send(head, n) != static_cast<int>(n))
            return false;
        if(len > 0 && socket->send(payload, len) != static_cast<int>(len))
            return false;
        return true;
    }

    /**
     * @brief Receive exactly `len` bytes within `timeout` seconds.
     *
     * @return false when the connection closed, failed or timed out
     */
    bool receiveAll(uint8_t* buf, std::size_t len, double timeout)
    {
        std::size_t got = 0;
        while(got < len)
        {
            if(stopping.load())
            {
                errno = ECONNRESET;
                return false;
            }
            const int n = socket->receive(buf + got, len - got);
            if(n > 0)
            {
                got += static_cast<std::size_t>(n);
                lastReceive = now();
                continue;
            }
            if(n == 0)
            {
                errno = ECONNRESET;   // closed by the server (not an idle timeout)
                return false;
            }
            if(errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)
                return false;
            if(got == 0 && timeout >= 0)
                return false;   // idle: let the caller check liveness
        }
        return true;
    }

    void run();
};

// ===========================================================================
// Channel
// ===========================================================================

/**
 * @brief A CA channel: searched over UDP, then created on its server's circuit;
 *        reconnects by itself.
 */
struct CAChannel : Channel, std::enable_shared_from_this<CAChannel>
{
    /** @brief Where the channel is in its life. */
    enum State { SEARCHING, CONNECTING, CONNECTED, CLOSED };
    /**
     * @brief One monitor: the events wanted, the callback, and whether
     *        EVENT_ADD was sent on the current circuit.
     */
    struct Sub
    {
        unsigned mask;
        MonitorCallback callback;
        bool active;    ///< EVENT_ADD sent on the current circuit
    };

    std::weak_ptr<Context::Impl> ctx;
    std::string name_;
    uint32_t cid;
    /** @brief Guarded by the context mutex. */
    State state;
    uint32_t sid;
    uint16_t native;
    uint32_t count;
    uint32_t rights;
    Display display_;
    std::shared_ptr<Circuit> circuit;
    double nextSearch;
    double searchInterval;
    std::vector<ConnectionCallback> connectionCallbacks;
    std::map<uint32_t, Sub> subs;

    /**
     * @brief A channel `n` with client id `id` (the search starts when it is
     *        added to the context).
     */
    CAChannel(const std::shared_ptr<Context::Impl>& c, const std::string& n, uint32_t id)
        : ctx(c), name_(n), cid(id), state(SEARCHING), sid(0), native(DBR_DOUBLE), count(0),
          rights(0), display_(), circuit(), nextSearch(0), searchInterval(0.03)
    {
    }

    /** @brief The PV name. */
    const std::string& name() const override { return name_; }
    bool connected() const override;
    std::size_t elementCount() const override;
    std::string nativeType() const override;
    bool writable() const override;
    Display display() const override;
    void onConnection(const ConnectionCallback& callback) override;
    void get(const GetCallback& callback) override;
    bool put(const Value& value, const PutCallback& callback) override;
    std::shared_ptr<Subscription> monitor(unsigned mask, const MonitorCallback& callback) override;
    void close() override;

    /** @brief Under the context mutex, with a connected circuit. */
    void sendEventAdd(uint32_t subid, Sub& s)
    {
        uint8_t body[16];
        std::memset(body, 0, sizeof body);
        store16(body + 12, static_cast<uint16_t>(s.mask));
        s.active = circuit && circuit->send(
            makeHeader(CMD_EVENT_ADD, 16, static_cast<uint16_t>(DBR_TIME_STRING + native), 0, sid, subid),
            body, sizeof body);
    }

    Data makeData(const DbrSource& src) const
    {
        Data d;
        d.display = display_;
        if(native == DBR_STRING)
            d.value = Value(src.strings);
        else if(native == DBR_ENUM)
            d.value = Value::enumIndex(src.numbers.empty() ? 0 : static_cast<int>(src.numbers[0]),
                                       display_.enumStrings);
        else
            d.value = Value(src.numbers);
        d.alarm.severity = src.severity;
        d.alarm.status = src.status;
        d.alarm.message = (src.status >= 0 && src.status < 22) ? kConditions[src.status] : "UNKNOWN";
        if(src.secPastEpoch != 0)
            d.time.secondsPastEpoch = static_cast<int64_t>(src.secPastEpoch) + kEpicsEpochOffset;
        d.time.nanoseconds = static_cast<int32_t>(src.nsec);
        return d;
    }
};

/** @brief A CA monitor handle; cancel() sends EVENT_CANCEL. */
struct CASubscription : Subscription
{
    std::weak_ptr<Context::Impl> ctx;
    std::weak_ptr<CAChannel> channel;
    uint32_t subid;
    std::atomic<bool> cancelled;

    /** @brief A monitor of channel `ch` with subscription id `id`. */
    CASubscription(const std::shared_ptr<Context::Impl>& c, const std::shared_ptr<CAChannel>& ch,
                   uint32_t id)
        : ctx(c), channel(ch), subid(id), cancelled(false)
    {
    }
    /** @brief Cancels the monitor. */
    ~CASubscription() { cancel(); }

    /**
     * @brief Stop the monitor: forget the callback and cancel it on the server.
     */
    void cancel() override
    {
        if(cancelled.exchange(true))
            return;
        std::shared_ptr<Context::Impl> c = ctx.lock();
        std::shared_ptr<CAChannel> ch = channel.lock();
        if(!c || !ch)
            return;
        osal::LockGuard lock(*c->mutex);
        std::map<uint32_t, CAChannel::Sub>::iterator it = ch->subs.find(subid);
        if(it == ch->subs.end())
            return;
        if(it->second.active && ch->state == CAChannel::CONNECTED && ch->circuit)
            ch->circuit->send(makeHeader(CMD_EVENT_CANCEL, 0,
                                         static_cast<uint16_t>(DBR_TIME_STRING + ch->native), 0,
                                         ch->sid, subid));
        ch->subs.erase(it);
        c->subscriptionChannel.erase(subid);
    }
};

/** @brief True while connected. */
bool CAChannel::connected() const
{
    std::shared_ptr<Context::Impl> c = ctx.lock();
    if(!c) return false;
    osal::LockGuard lock(*c->mutex);
    return state == CONNECTED;
}

std::size_t CAChannel::elementCount() const
{
    std::shared_ptr<Context::Impl> c = ctx.lock();
    if(!c) return 0;
    osal::LockGuard lock(*c->mutex);
    return state == CONNECTED ? count : 0;
}

/** @brief The native DBF type name, when connected. */
std::string CAChannel::nativeType() const
{
    std::shared_ptr<Context::Impl> c = ctx.lock();
    if(!c) return std::string();
    osal::LockGuard lock(*c->mutex);
    return (state == CONNECTED && native < 7) ? kTypeNames[native] : std::string();
}

/** @brief True when the server's access rights allow writes. */
bool CAChannel::writable() const
{
    std::shared_ptr<Context::Impl> c = ctx.lock();
    if(!c) return false;
    osal::LockGuard lock(*c->mutex);
    return state == CONNECTED && (rights & 2) != 0;
}

Display CAChannel::display() const
{
    std::shared_ptr<Context::Impl> c = ctx.lock();
    if(!c) return Display();
    osal::LockGuard lock(*c->mutex);
    return display_;
}

void CAChannel::onConnection(const ConnectionCallback& callback)
{
    std::shared_ptr<Context::Impl> c = ctx.lock();
    if(!c || !callback) return;
    bool up;
    {
        osal::LockGuard lock(*c->mutex);
        connectionCallbacks.push_back(callback);
        up = state == CONNECTED;
    }
    if(up)
        callback(true);
}

/**
 * @brief READ_NOTIFY as DBR_TIME_\<native type> (value, alarm, time stamp); on
 *        a channel that is not connected the callback gets an error at once.
 */
void CAChannel::get(const GetCallback& callback)
{
    std::shared_ptr<Context::Impl> c = ctx.lock();
    if(!c) return;
    {
        osal::LockGuard lock(*c->mutex);
        if(state == CONNECTED && circuit)
        {
            const uint32_t ioid = c->nextIoid++;
            Context::Impl::Pending p;
            p.kind = Context::Impl::Pending::GET;
            p.cid = cid;
            p.get = callback;
            c->pending[ioid] = p;
            if(circuit->send(makeHeader(CMD_READ_NOTIFY, 0,
                                        static_cast<uint16_t>(DBR_TIME_STRING + native), 0, sid, ioid)))
                return;
            c->pending.erase(ioid);
        }
    }
    if(callback)
        callback(Status::error(ECA_DISCONN, "channel not connected"), Data());
}

/**
 * @brief A put.
 *
 * Text goes as DBR_STRING, an enum as DBR_ENUM, numbers as DBR_DOUBLE; the
 * server converts. Without a callback a plain WRITE, with one a WRITE_NOTIFY
 * (completion after the record has processed). More elements than the channel
 * holds: refused, nothing sent (ECA_BADCOUNT).
 */
bool CAChannel::put(const Value& value, const PutCallback& callback)
{
    std::shared_ptr<Context::Impl> c = ctx.lock();
    if(!c || value.empty()) return false;

    /* The request type follows the value: text as DBR_STRING, an enum as
     * DBR_ENUM, numbers as DBR_DOUBLE; the server converts. */
    DbrSource src;
    uint16_t type;
    if(value.kind() == Value::STRING)
    {
        type = DBR_STRING;
        src.nativeType = DBR_STRING;
        src.strings = value.strings();
    }
    else
    {
        type = value.kind() == Value::ENUM ? DBR_ENUM : DBR_DOUBLE;
        src.nativeType = type;
        src.numbers = value.numbers();
    }
    const uint32_t n = static_cast<uint32_t>(value.size());
    const uint32_t size = pad8(dbrPayloadSize(type, n));
    std::vector<uint8_t> body(size, 0);
    if(encodeDbr(type, src, n, body.data()) != ECA_NORMAL)
        return false;

    osal::LockGuard lock(*c->mutex);
    if(state != CONNECTED || !circuit)
        return false;
    if(n > count)
        return false;   // more elements than the channel holds (ECA_BADCOUNT): nothing sent
    if(!callback)
        return circuit->send(makeHeader(CMD_WRITE, size, type, n, sid, 0), body.data(), body.size());
    const uint32_t ioid = c->nextIoid++;
    Context::Impl::Pending p;
    p.kind = Context::Impl::Pending::PUT;
    p.cid = cid;
    p.put = callback;
    c->pending[ioid] = p;
    if(circuit->send(makeHeader(CMD_WRITE_NOTIFY, size, type, n, sid, ioid), body.data(), body.size()))
        return true;
    c->pending.erase(ioid);
    return false;
}

/**
 * @brief EVENT_ADD with the DBE mask (default value and alarm).
 *
 * It lives as long as the returned Subscription and is added again after a
 * reconnect.
 */
std::shared_ptr<Subscription> CAChannel::monitor(unsigned mask, const MonitorCallback& callback)
{
    std::shared_ptr<Context::Impl> c = ctx.lock();
    if(!c) return std::shared_ptr<Subscription>();
    osal::LockGuard lock(*c->mutex);
    const uint32_t subid = c->nextSubid++;
    Sub s;
    s.mask = mask == 0 ? (kEventValue | kEventAlarm) : mask;
    s.callback = callback;
    s.active = false;
    Sub& stored = subs[subid] = s;
    c->subscriptionChannel[subid] = cid;
    if(state == CONNECTED)
        sendEventAdd(subid, stored);
    return std::shared_ptr<Subscription>(new CASubscription(c, shared_from_this(), subid));
}

/** @brief CLEAR_CHANNEL if connected, then drop the channel's requests. */
void CAChannel::close()
{
    std::shared_ptr<Context::Impl> c = ctx.lock();
    if(!c) return;
    std::shared_ptr<CAChannel> self;   // keep alive until we leave
    osal::LockGuard lock(*c->mutex);
    if(state == CLOSED)
        return;
    if(state == CONNECTED && circuit)
        circuit->send(makeHeader(CMD_CLEAR_CHANNEL, 0, 0, 0, sid, cid));
    for(std::map<uint32_t, Sub>::iterator it = subs.begin(); it != subs.end(); ++it)
        c->subscriptionChannel.erase(it->first);
    subs.clear();
    connectionCallbacks.clear();
    state = CLOSED;
    circuit.reset();
    std::map<uint32_t, std::shared_ptr<CAChannel> >::iterator it = c->channels.find(cid);
    if(it != c->channels.end())
    {
        self = it->second;
        c->channels.erase(it);
    }
}

// ===========================================================================
// Context::Impl
// ===========================================================================

/** @brief Opens the UDP socket and reads the address list from `c`. */
Context::Impl::Impl(const Config& c)
    : config(c), mutex(osal::createMutex()), udp(osal::createUdpSocket()), searchTask(0),
      running(false), nextCid(1), nextIoid(1), nextSubid(1)
{
    for(std::size_t i = 0; i < config.caAddressList.size(); ++i)
    {
        const std::string& entry = config.caAddressList[i];
        const std::string::size_type colon = entry.find(':');
        uint16_t port = config.caServerPort;
        std::string host = entry;
        if(colon != std::string::npos)
        {
            host = entry.substr(0, colon);
            const long p = std::strtol(entry.c_str() + colon + 1, 0, 10);
            if(p > 0 && p < 65536)
                port = static_cast<uint16_t>(p);
        }
        searchTargets.push_back(std::make_pair(host, port));
    }
    if(config.caAutoAddressList)
        searchTargets.push_back(std::make_pair(std::string("255.255.255.255"), config.caServerPort));
}

/** @brief Stops the tasks and closes every circuit. */
Context::Impl::~Impl()
{
    stop();
    delete searchTask;
    if(udp != 0)
        udp->close();
    delete udp;
    delete mutex;
}

/** @brief Bind the UDP search socket and start the search task. */
void Context::Impl::start()
{
    if(udp == 0 || !udp->bind(0))
        return;
    udp->setBroadcastEnabled(true);
    running.store(true);
    std::weak_ptr<Impl> weak = shared_from_this();
    searchTask = osal::createTask([weak]()
    {
        if(std::shared_ptr<Impl> self = weak.lock())
            self->searchLoop();
    }, "PARASclientSearch", 0);
    if(searchTask == 0 || !searchTask->start())
        running.store(false);
}

/** @brief Stop the search task and every circuit's task. */
void Context::Impl::stop()
{
    if(!running.exchange(false))
        return;
    if(searchTask != 0)
        searchTask->join();
    std::vector<std::shared_ptr<Circuit> > all;
    {
        osal::LockGuard lock(*mutex);
        for(std::map<std::string, std::shared_ptr<Circuit> >::iterator it = circuits.begin();
            it != circuits.end(); ++it)
            all.push_back(it->second);
        all.insert(all.end(), deadCircuits.begin(), deadCircuits.end());
        circuits.clear();
        deadCircuits.clear();
        channels.clear();
        pending.clear();
    }
    for(std::size_t i = 0; i < all.size(); ++i)
    {
        all[i]->stopping.store(true);
        if(all[i]->socket != 0)
            all[i]->socket->shutdown();
        if(all[i]->task != 0)
            all[i]->task->join();
    }
}

/**
 * @brief The search task: receive replies, and send the searches that are due.
 *
 * Each unanswered search doubles the channel's interval, up to
 * EPICS_CA_MAX_SEARCH_PERIOD, as EPICS does.
 */
void Context::Impl::searchLoop()
{
    uint8_t buf[2048];
    char from[64];
    while(running.load())
    {
        uint16_t fromPort = 0;
        const int n = udp->receiveFrom(buf, sizeof buf, from, sizeof from, fromPort);
        if(n > 0)
            onDatagram(buf, n, from);

        std::vector<std::shared_ptr<CAChannel> > due;
        std::vector<std::shared_ptr<Circuit> > reap;
        {
            osal::LockGuard lock(*mutex);
            const double t = now();
            for(std::map<uint32_t, std::shared_ptr<CAChannel> >::iterator it = channels.begin();
                it != channels.end(); ++it)
            {
                CAChannel& ch = *it->second;
                if(ch.state != CAChannel::SEARCHING || ch.nextSearch > t)
                    continue;
                due.push_back(it->second);
                ch.nextSearch = t + ch.searchInterval;
                ch.searchInterval = std::min(ch.searchInterval * 2, config.caMaxSearchPeriod);
            }
            reap.swap(deadCircuits);
        }
        if(!due.empty())
            sendSearches(due);
        for(std::size_t i = 0; i < reap.size(); ++i)
            if(reap[i]->task != 0)
                reap[i]->task->join();
    }
}

/**
 * @brief Datagrams of up to about 1 kB: a VERSION, then one SEARCH per name, to
 *        every address of EPICS_CA_ADDR_LIST (and the broadcast address with
 *        EPICS_CA_AUTO_ADDR_LIST).
 */
void Context::Impl::sendSearches(const std::vector<std::shared_ptr<CAChannel> >& due)
{
    /* Datagrams of up to ~1 kB: VERSION, then SEARCH requests. */
    std::vector<uint8_t> datagram;
    std::size_t next = 0;
    while(next < due.size())
    {
        datagram.assign(kHeaderSize, 0);
        encodeHeader(makeHeader(CMD_VERSION, 0, 0, kMinorVersion, 0, 0), kMinorVersion, datagram.data());
        while(next < due.size() && datagram.size() < 1024)
        {
            uint32_t size = 0;
            const std::string name = paddedText(due[next]->name_, size);
            const std::size_t at = datagram.size();
            datagram.resize(at + kHeaderSize + size);
            encodeHeader(makeHeader(CMD_SEARCH, size, kDontReply, kMinorVersion,
                                    due[next]->cid, due[next]->cid), kMinorVersion, &datagram[at]);
            std::memcpy(&datagram[at + kHeaderSize], name.data(), size);
            ++next;
        }
        for(std::size_t i = 0; i < searchTargets.size(); ++i)
            udp->sendTo(datagram.data(), datagram.size(), searchTargets[i].first.c_str(),
                        searchTargets[i].second);
    }
}

/**
 * @brief Search replies: a channel still searching gets the server's address
 *        and a circuit (one TCP connection per server, shared by its channels).
 */
void Context::Impl::onDatagram(const uint8_t* data, int len, const char* from)
{
    std::size_t at = 0;
    while(at + kHeaderSize <= static_cast<std::size_t>(len))
    {
        Header h;
        const int used = decodeHeader(data + at, len - at, h, kMinorVersion, 1024, false);
        if(used <= 0 || at + used + h.payloadSize > static_cast<std::size_t>(len))
            return;
        if(h.command == CMD_SEARCH)
        {
            const uint32_t cid = h.parameter2;
            const std::string address = h.parameter1 == 0xFFFFFFFFu ? std::string(from)
                                                                     : ipText(h.parameter1);
            const uint16_t port = h.dataType;
            osal::LockGuard lock(*mutex);
            std::map<uint32_t, std::shared_ptr<CAChannel> >::iterator it = channels.find(cid);
            if(it != channels.end() && it->second->state == CAChannel::SEARCHING)
            {
                CAChannel& ch = *it->second;
                ch.state = CAChannel::CONNECTING;
                ch.circuit = circuitFor(address, port);
                if(ch.circuit && ch.circuit->ready.load())
                    sendCreate(ch);
            }
        }
        at += used + h.payloadSize;
    }
}

/** @brief Under `mutex`. */
std::shared_ptr<Circuit> Context::Impl::circuitFor(const std::string& address, uint16_t port)
{
    char key[96];
    std::snprintf(key, sizeof key, "%s:%u", address.c_str(), static_cast<unsigned>(port));
    std::map<std::string, std::shared_ptr<Circuit> >::iterator it = circuits.find(key);
    if(it != circuits.end())
        return it->second;
    std::shared_ptr<Circuit> c(new Circuit(shared_from_this(), address, port));
    std::weak_ptr<Circuit> weak = c;
    c->task = osal::createTask([weak]()
    {
        if(std::shared_ptr<Circuit> self = weak.lock())
            self->run();
    }, "PARASclientCircuit", 0);
    if(c->task == 0 || !c->task->start())
        return std::shared_ptr<Circuit>();
    circuits[key] = c;
    return c;
}

/** @brief Under `mutex`. */
void Context::Impl::sendCreate(CAChannel& ch)
{
    uint32_t size = 0;
    const std::string name = paddedText(ch.name_, size);
    ch.circuit->send(makeHeader(CMD_CREATE_CHAN, size, 0, 0, ch.cid, kMinorVersion),
                     reinterpret_cast<const uint8_t*>(name.data()), size);
}

/** @brief Under `mutex`. */
void Context::Impl::subscribeAll(CAChannel& ch)
{
    for(std::map<uint32_t, CAChannel::Sub>::iterator it = ch.subs.begin(); it != ch.subs.end(); ++it)
        ch.sendEventAdd(it->first, it->second);
}

/** @brief Under `mutex`: the channel lost its server; it searches again. */
void Context::Impl::backToSearching(CAChannel& ch, std::vector<std::function<void()> >& calls)
{
    const bool wasConnected = ch.state == CAChannel::CONNECTED;
    ch.state = CAChannel::SEARCHING;
    ch.circuit.reset();
    ch.sid = 0;
    ch.nextSearch = now() + 0.1;
    ch.searchInterval = 0.03;
    for(std::map<uint32_t, CAChannel::Sub>::iterator it = ch.subs.begin(); it != ch.subs.end(); ++it)
        it->second.active = false;
    for(std::map<uint32_t, Pending>::iterator it = pending.begin(); it != pending.end();)
    {
        if(it->second.cid != ch.cid) { ++it; continue; }
        if(it->second.kind == Pending::GET && it->second.get)
        {
            GetCallback cb = it->second.get;
            calls.push_back([cb]() { cb(Status::error(ECA_DISCONN, "channel disconnected"), Data()); });
        }
        if(it->second.kind == Pending::PUT && it->second.put)
        {
            PutCallback cb = it->second.put;
            calls.push_back([cb]() { cb(Status::error(ECA_DISCONN, "channel disconnected")); });
        }
        pending.erase(it++);
    }
    if(wasConnected)
        for(std::size_t i = 0; i < ch.connectionCallbacks.size(); ++i)
        {
            ConnectionCallback cb = ch.connectionCallbacks[i];
            calls.push_back([cb]() { cb(false); });
        }
}

/** @brief A circuit connected: create every channel waiting for it. */
void Context::Impl::circuitReady(Circuit* circuit)
{
    osal::LockGuard lock(*mutex);
    circuit->ready.store(true);
    for(std::map<uint32_t, std::shared_ptr<CAChannel> >::iterator it = channels.begin();
        it != channels.end(); ++it)
        if(it->second->state == CAChannel::CONNECTING && it->second->circuit.get() == circuit)
            sendCreate(*it->second);
}

/**
 * @brief A circuit closed: its channels report the disconnect and search again.
 */
void Context::Impl::circuitDown(Circuit* circuit)
{
    std::vector<std::function<void()> > calls;
    {
        osal::LockGuard lock(*mutex);
        for(std::map<uint32_t, std::shared_ptr<CAChannel> >::iterator it = channels.begin();
            it != channels.end(); ++it)
            if(it->second->circuit.get() == circuit)
                backToSearching(*it->second, calls);
        for(std::map<std::string, std::shared_ptr<Circuit> >::iterator it = circuits.begin();
            it != circuits.end(); ++it)
            if(it->second.get() == circuit)
            {
                deadCircuits.push_back(it->second);
                circuits.erase(it);
                break;
            }
    }
    for(std::size_t i = 0; i < calls.size(); ++i)
        calls[i]();
}

/**
 * @brief A circuit's task: connect, send VERSION, HOST_NAME and CLIENT_NAME
 *        (the identity the server's access security sees), then read messages.
 *
 * A silent server gets an ECHO; no answer means it is dead.
 */
void Circuit::run()
{
    std::shared_ptr<Context::Impl> c = ctx.lock();
    if(!c)
        return;
    if(!socket->connect(address.c_str(), port, 3000))
    {
        c->circuitDown(this);
        return;
    }
    socket->setReceiveTimeoutSeconds(1);

    uint32_t size = 0;
    const std::string host = paddedText(c->config.hostName, size);
    const uint32_t hostSize = size;
    const std::string user = paddedText(c->config.userName, size);
    const uint32_t userSize = size;
    if(!send(makeHeader(CMD_VERSION, 0, 0, kMinorVersion, 0, 0)) ||
       !send(makeHeader(CMD_HOST_NAME, hostSize, 0, 0, 0, 0),
             reinterpret_cast<const uint8_t*>(host.data()), hostSize) ||
       !send(makeHeader(CMD_CLIENT_NAME, userSize, 0, 0, 0, 0),
             reinterpret_cast<const uint8_t*>(user.data()), userSize))
    {
        c->circuitDown(this);
        return;
    }
    lastReceive = now();
    c->circuitReady(this);

    std::vector<uint8_t> payload;
    uint8_t head[kExtendedHeaderSize];
    while(!stopping.load() && c->running.load())
    {
        if(!receiveAll(head, kHeaderSize, 1.0))
        {
            if(stopping.load())
                break;
            const double idle = now() - lastReceive;
            if(errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
            {
                if(idle > c->config.connectionTimeout)
                    break;                                   // dead server
                if(idle > 15.0 && !echoSent)
                {
                    echoSent = true;
                    send(makeHeader(CMD_ECHO, 0, 0, 0, 0, 0));
                }
                continue;
            }
            break;                                           // closed or error
        }
        echoSent = false;
        Header h;
        int used = decodeHeader(head, kHeaderSize, h, kMinorVersion, 0x7FFFFFFF, false);
        if(used == DECODE_NEED_MORE)
        {
            if(!receiveAll(head + kHeaderSize, kExtendedHeaderSize - kHeaderSize, -1))
                break;
            used = decodeHeader(head, kExtendedHeaderSize, h, kMinorVersion, 0x7FFFFFFF, false);
        }
        if(used <= 0)
            break;
        payload.resize(h.payloadSize);
        if(h.payloadSize > 0 && !receiveAll(payload.data(), h.payloadSize, -1))
            break;
        c->onMessage(this, h, payload.data());
    }
    c->circuitDown(this);
}

/**
 * @brief One message from a server, by command: channel created (with its
 *        native type and count), access rights, read/write replies, monitor
 *        events, errors, echo.
 *
 * Callbacks are collected and run after the lock.
 */
void Context::Impl::onMessage(Circuit* circuit, const Header& h, const uint8_t* payload)
{
    std::vector<std::function<void()> > calls;
    {
        osal::LockGuard lock(*mutex);
        switch(h.command)
        {
        case CMD_ACCESS_RIGHTS:
        {
            std::map<uint32_t, std::shared_ptr<CAChannel> >::iterator it = channels.find(h.parameter1);
            if(it != channels.end())
                it->second->rights = h.parameter2;
            break;
        }
        case CMD_CREATE_CHAN:
        {
            std::map<uint32_t, std::shared_ptr<CAChannel> >::iterator it = channels.find(h.parameter1);
            if(it == channels.end() || it->second->circuit.get() != circuit)
                break;
            CAChannel& ch = *it->second;
            ch.sid = h.parameter2;
            ch.native = h.dataType < 7 ? h.dataType : static_cast<uint16_t>(DBR_DOUBLE);
            ch.count = h.dataCount;
            /* Metadata first; the channel is connected when it arrives. */
            const uint32_t ioid = nextIoid++;
            Pending p;
            p.kind = Pending::META;
            p.cid = ch.cid;
            pending[ioid] = p;
            const uint16_t meta = ch.native == DBR_STRING ? static_cast<uint16_t>(DBR_TIME_STRING)
                                                          : static_cast<uint16_t>(DBR_CTRL_STRING + ch.native);
            circuit->send(makeHeader(CMD_READ_NOTIFY, 0, meta, 1, ch.sid, ioid));
            break;
        }
        case CMD_CREATE_CH_FAIL:
        case CMD_SERVER_DISCONN:
        {
            std::map<uint32_t, std::shared_ptr<CAChannel> >::iterator it = channels.find(h.parameter1);
            if(it != channels.end() && it->second->circuit.get() == circuit)
                backToSearching(*it->second, calls);
            break;
        }
        case CMD_READ_NOTIFY:
        case CMD_WRITE_NOTIFY:
        {
            std::map<uint32_t, Pending>::iterator pit = pending.find(h.parameter2);
            if(pit == pending.end())
                break;
            const Pending p = pit->second;
            pending.erase(pit);
            std::map<uint32_t, std::shared_ptr<CAChannel> >::iterator it = channels.find(p.cid);
            if(it == channels.end())
                break;
            CAChannel& ch = *it->second;
            const uint32_t eca = h.parameter1;
            if(p.kind == Pending::PUT)
            {
                if(p.put)
                {
                    PutCallback cb = p.put;
                    const Status s = eca == ECA_NORMAL ? Status() : Status::error(eca, "put failed");
                    calls.push_back([cb, s]() { cb(s); });
                }
                break;
            }
            DbrSource src;
            const bool decoded = eca == ECA_NORMAL &&
                decodeDbr(h.dataType, h.dataCount, payload, h.payloadSize, src) == ECA_NORMAL;
            if(p.kind == Pending::META)
            {
                if(decoded)
                {
                    Display& d = ch.display_;
                    d = Display();
                    d.units = src.units;
                    d.precision = src.precision;
                    d.lowDisplay = src.lowerDisplay;   d.highDisplay = src.upperDisplay;
                    d.lowAlarm = src.lowerAlarm;       d.highAlarm = src.upperAlarm;
                    d.lowWarning = src.lowerWarning;   d.highWarning = src.upperWarning;
                    d.lowControl = src.lowerControl;   d.highControl = src.upperControl;
                    d.enumStrings = src.enumStrings;
                }
                ch.state = CAChannel::CONNECTED;
                subscribeAll(ch);
                for(std::size_t i = 0; i < ch.connectionCallbacks.size(); ++i)
                {
                    ConnectionCallback cb = ch.connectionCallbacks[i];
                    calls.push_back([cb]() { cb(true); });
                }
                break;
            }
            if(p.get)
            {
                GetCallback cb = p.get;
                const Data d = ch.makeData(src);
                const Status s = decoded ? Status() : Status::error(eca, "get failed");
                calls.push_back([cb, s, d]() { cb(s, d); });
            }
            break;
        }
        case CMD_EVENT_ADD:
        {
            std::map<uint32_t, uint32_t>::iterator sc = subscriptionChannel.find(h.parameter2);
            if(sc == subscriptionChannel.end() || (h.payloadSize == 0 && h.dataCount == 0))
                break;   // cancelled, or the cancel confirmation
            std::map<uint32_t, std::shared_ptr<CAChannel> >::iterator it = channels.find(sc->second);
            if(it == channels.end())
                break;
            CAChannel& ch = *it->second;
            std::map<uint32_t, CAChannel::Sub>::iterator sub = ch.subs.find(h.parameter2);
            if(sub == ch.subs.end() || !sub->second.callback || h.parameter1 != ECA_NORMAL)
                break;
            DbrSource src;
            if(decodeDbr(h.dataType, h.dataCount, payload, h.payloadSize, src) != ECA_NORMAL)
                break;
            MonitorCallback cb = sub->second.callback;
            const Data d = ch.makeData(src);
            calls.push_back([cb, d]() { cb(d); });
            break;
        }
        case CMD_ERROR:
        {
            /* Payload: the failed request's header, then a message. */
            if(h.payloadSize < kHeaderSize)
                break;
            Header req;
            if(decodeHeader(payload, h.payloadSize, req, kMinorVersion, 0x7FFFFFFF, false) <= 0)
                break;
            std::map<uint32_t, Pending>::iterator pit = pending.find(req.parameter2);
            if(pit == pending.end())
                break;
            const Pending p = pit->second;
            pending.erase(pit);
            /* The message, bounded by the payload (a server need not end it with NUL). */
            const char* message = reinterpret_cast<const char*>(payload + kHeaderSize);
            const std::size_t room = h.payloadSize - kHeaderSize;
            const std::string text = room > 0 ? std::string(message, boundedLength(message, room)) : "error";
            const Status s = Status::error(h.parameter2, text);
            if(p.kind == Pending::GET && p.get)
            {
                GetCallback cb = p.get;
                calls.push_back([cb, s]() { cb(s, Data()); });
            }
            if(p.kind == Pending::PUT && p.put)
            {
                PutCallback cb = p.put;
                calls.push_back([cb, s]() { cb(s); });
            }
            break;
        }
        default:   // VERSION, ECHO, CLEAR_CHANNEL replies
            break;
        }
    }
    for(std::size_t i = 0; i < calls.size(); ++i)
        calls[i]();
}

// ===========================================================================
// Context
// ===========================================================================

/** @brief A client context with `config`; starts its tasks. */
Context::Context(const Config& config)
    : impl_(new Impl(config))
{
    impl_->start();
}

/** @brief Stops the context: channels close, callbacks stop. */
Context::~Context()
{
    close();
}

void Context::close()
{
    std::shared_ptr<PVAImpl> pva;
    if(impl_)
    {
        osal::LockGuard lock(*impl_->mutex);
        pva.swap(pva_);
    }
    if(pva)
        detail::pvaStop(pva);
    if(impl_)
        impl_->stop();
}

std::string Context::tlsDescription() const
{
    std::shared_ptr<PVAImpl> pva;
    {
        osal::LockGuard lock(*impl_->mutex);
        if(!pva_)
            const_cast<Context*>(this)->pva_ = detail::pvaStart(impl_->config);
        pva = pva_;
    }
    return detail::pvaTlsDescription(pva);
}

/**
 * @brief A channel by name.
 *
 * "ca://" or "pva://" in front chooses the protocol; otherwise the default
 * provider (PARAS_CLIENT_PROVIDER).
 */
std::shared_ptr<Channel> Context::channel(const std::string& requested)
{
    std::string name = requested;
    bool pvaName = impl_->config.defaultProvider == "pva";
    if(name.compare(0, 5, "ca://") == 0)
    {
        name = name.substr(5);
        pvaName = false;
    }
    else if(name.compare(0, 6, "pva://") == 0)
    {
        name = name.substr(6);
        pvaName = true;
    }
    if(pvaName)
    {
        std::shared_ptr<PVAImpl> pva;
        {
            osal::LockGuard lock(*impl_->mutex);
            if(!pva_)
                pva_ = detail::pvaStart(impl_->config);   // created on first use
            pva = pva_;
        }
        return detail::pvaChannel(pva, name);
    }
    std::shared_ptr<CAChannel> ch;
    {
        osal::LockGuard lock(*impl_->mutex);
        ch.reset(new CAChannel(impl_, name, impl_->nextCid++));
        ch->nextSearch = now();   // the search task sends the first search at once
        impl_->channels[ch->cid] = ch;
    }
    if(impl_->running.load())
    {
        std::vector<std::shared_ptr<CAChannel> > first(1, ch);
        {
            osal::LockGuard lock(*impl_->mutex);
            ch->nextSearch = now() + ch->searchInterval;
            ch->searchInterval *= 2;
        }
        impl_->sendSearches(first);
    }
    return ch;
}

} // namespace client
} // namespace paras
