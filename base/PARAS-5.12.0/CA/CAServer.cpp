// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file CAServer.cpp
 * @brief The Channel Access server (see CAServer.h for the tasks). How a client
 * talks to it, in order:
 *   1. search (UDP): "who has LINAC:BPM01?" -> we answer with our TCP port
 *      if the record exists
 *   2. the client opens a TCP connection (a "circuit"), says who it is
 *      (CLIENT_NAME, HOST_NAME) and creates a channel per PV (CREATE_CHAN)
 *   3. on the channel: READ_NOTIFY (get), WRITE / WRITE_NOTIFY (put, with or
 *      without completion), EVENT_ADD (subscribe), EVENT_CANCEL, CLEAR_CHANNEL
 *   4. beacons on UDP tell clients the server is up, so they reconnect fast
 *      after the IOC restarts
 * Every message is a 16-byte header (command, payload size, data type,
 * count, two parameters), extended to 24 bytes for large payloads, then the
 * payload (CAWire.cpp).
 */
#include "CAServer.h"

#include "CAWire.h"
#include "OSALConfig.h"
#include "OSALEvent.h"
#include "OSALMutex.h"
#include "OSALSocket.h"
#include "OSALTask.h"
#include "PVALog.h"

#include "OSALTime.h"

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <map>

namespace paras {
namespace ca {

namespace {

const std::size_t kMaxNameLength = 1024;   ///< PV, host and user names
const unsigned    kBeaconFirstMs = 20;
const unsigned    kBeaconMaxMs   = 15000;
const unsigned    kReapEveryMs   = 500;    ///< closed circuits are freed this often
const std::size_t kReceiveChunk  = 4096;

/** @brief A header with every field given. */
Header makeHeader(uint16_t command, uint32_t payload, uint16_t type,
                  uint32_t count, uint32_t p1, uint32_t p2)
{
    Header h;
    h.command = command;
    h.payloadSize = payload;
    h.dataType = type;
    h.dataCount = count;
    h.parameter1 = p1;
    h.parameter2 = p2;
    return h;
}

/** @brief Append a standard (16-byte) header to `out`. */
void appendHeader(std::vector<uint8_t>& out, const Header& h)
{
    uint8_t b[kExtendedHeaderSize];
    const std::size_t n = encodeHeader(h, 0, b);   // small messages only
    out.insert(out.end(), b, b + n);
}

} // namespace

// ===========================================================================
// Circuit: one TCP client
// ===========================================================================

/**
 * @brief One client's TCP connection (a CA "virtual circuit"): a receive task
 *        for requests and an event task for monitor updates.
 */
class CACircuit
{
public:
    CACircuit(CAServer& server, pva::osal::ITcpSocket* socket);
    ~CACircuit();

    bool start();
    void shutdown();            ///< any thread: unblock receive, stop tasks
    void join();                ///< reaper thread, after shutdown() or death
    /**
     * @brief True once the connection has ended (peer closed, error or
     *        shutdown).
     */
    bool dead() const { return dead_.load(); }
    /**
     * @brief start() has returned and the receive task has ended: join() will
     *        not block, and no other task is still setting the circuit up.
     */
    bool finished() const { return ready_.load() && (receiveDone_.load() || !receiveStarted_); }
    /** @brief start() has returned: from now the reaper may join the tasks. */
    void setReady() { ready_.store(true); }
    void notify(const std::string& record, uint16_t eventMask);
    void report(int level, unsigned index, std::string& out) const;
    /** @brief The circuit's number, for logs. */
    void setId(unsigned id) { id_ = id; }

private:
    /**
     * @brief One monitor (EVENT_ADD): its DBR type and count, the events the
     *        client wants (DBE_* mask) and those raised since the last update.
     */
    struct Subscription
    {
        uint16_t type;
        uint32_t count;
        uint16_t mask;      // what the client asked for (DBE_*)
        uint16_t pending;   // events raised since the last send
    };
    /**
     * @brief One channel the client created: its id, the name it asked for,
     *        what it resolved to and its monitors.
     */
    struct Channel
    {
        uint32_t cid;
        std::string name;   ///< as the client asked for it
        ChannelInfo info;
        std::map<uint32_t, Subscription> subs;
    };
    /**
     * @brief One monitor update to send, copied out under the lock so the send
     *        happens without it.
     */
    struct Work
    {
        uint32_t sid, subId;
        ChannelInfo info;
        Subscription sub;
    };

    void receiveLoop();
    void eventLoop();
    bool handle(const Header& h, const uint8_t* payload);

    void onCreateChannel(const Header& h, const uint8_t* payload);
    void onRead(const Header& h, uint16_t replyCommand);
    void onWrite(const Header& h, const uint8_t* payload, bool notify);
    void onEventAdd(const Header& h, const uint8_t* payload);
    void onEventCancel(const Header& h);
    void onClearChannel(const Header& h);
    void onSearch(const Header& h, const uint8_t* payload);

    bool findChannel(uint32_t sid, Channel& out);
    void sendEvent(uint32_t sid, uint32_t subId, const ChannelInfo& info,
                   const Subscription& sub);

    bool send(const Header& h, const uint8_t* payload, uint32_t payloadSize);
    void sendError(const Header& request, uint32_t cid, uint32_t eca, const char* message);

    CAServer& server_;
    const CARecordView& view_;
    pva::osal::ITcpSocket* socket_;
    pva::osal::ITask* receiveTask_;
    pva::osal::ITask* eventTask_;
    pva::osal::IMutex* sendMutex_;
    pva::osal::IMutex* stateMutex_;
    pva::osal::IEvent* wake_;
    pva::osal::Atomic<bool> dead_;
    pva::osal::Atomic<bool> stopping_;
    pva::osal::Atomic<bool> receiveDone_;
    pva::osal::Atomic<bool> ready_;   ///< start() has returned (set by the accept task)

    /** @brief Protected by stateMutex_. */
    std::map<uint32_t, Channel> channels_;   ///< by SID
    uint32_t nextSid_;
    bool eventsOn_;

    unsigned id_;   ///< for trace and report
    /** @brief Written by the receive task, read by both. */
    pva::osal::Atomic<uint16_t> peerMinor_;
    bool receiveStarted_, eventStarted_;
    /** @brief Receive task only. */
    bool namesLocked_;
    std::string hostName_, userName_;
};

/**
 * @brief A circuit on an accepted `socket` (taken over); start() starts its
 *        tasks.
 */
CACircuit::CACircuit(CAServer& server, pva::osal::ITcpSocket* socket)
    : server_(server), view_(server.view()), socket_(socket),
      receiveTask_(0), eventTask_(0),
      sendMutex_(pva::osal::createMutex()),
      stateMutex_(pva::osal::createMutex()),
      wake_(pva::osal::createEvent()),
      dead_(false), stopping_(false), receiveDone_(false), ready_(false),
      channels_(), nextSid_(1), eventsOn_(true),
      id_(0), peerMinor_(0), receiveStarted_(false), eventStarted_(false),
      namesLocked_(false), hostName_(), userName_()
{
}

/**
 * @brief Frees the tasks, closes and deletes the socket, frees the mutexes and
 *        the event.
 */
CACircuit::~CACircuit()
{
    delete receiveTask_;
    delete eventTask_;
    if(socket_ != 0)
    {
        socket_->close();
        delete socket_;
    }
    delete wake_;
    delete stateMutex_;
    delete sendMutex_;
}

/**
 * @brief A new client circuit: send our VERSION first (before reading anything,
 *        as RSRV 3.14.12 and later do), then start its two tasks: one receives
 *        and handles requests, one sends monitor events.
 */
bool CACircuit::start()
{
    if(sendMutex_ == 0 || stateMutex_ == 0 || wake_ == 0)
        return false;

    /* Version first, before reading anything (RSRV >= 3.14.12). */
    if(!send(makeHeader(CMD_VERSION, 0, 0, kMinorVersion, 0, 0), 0, 0))
        return false;

    receiveTask_ = pva::osal::createTask([this]() { receiveLoop(); }, "CAcircRx", PARAS_CA_TASK_STACK_BYTES, pva::osal::kPriorityNetwork);
    eventTask_   = pva::osal::createTask([this]() { eventLoop(); },   "CAcircEv", PARAS_CA_TASK_STACK_BYTES, pva::osal::kPriorityNetwork);
    if(receiveTask_ == 0 || eventTask_ == 0)
        return false;
    eventStarted_ = eventTask_->start();
    if(!eventStarted_)
        return false;
    receiveStarted_ = receiveTask_->start();
    return receiveStarted_;
}

void CACircuit::shutdown()
{
    stopping_.store(true);
    if(socket_ != 0)
        socket_->shutdown();
    wake_->signal();
}

void CACircuit::join()
{
    if(receiveStarted_) receiveTask_->join();
    stopping_.store(true);
    wake_->signal();
    if(eventStarted_) eventTask_->join();
    receiveStarted_ = eventStarted_ = false;
}

/**
 * @brief The events a record's processing raises on one of its channels.
 *
 * VAL carries the record's mask. Of the field channels, SEVR and STAT change
 * with the alarm and NORD with the value; the other fields are fixed at load
 * time in PARAS, so they never post (as an EPICS field posts only when it is
 * written).
 */
static uint16_t channelEvents(FieldId field, uint16_t recordMask)
{
    switch(field)
    {
    case F_VAL:
        return recordMask;
    case F_SEVR:
    case F_STAT:
        return (recordMask & DBE_ALARM) ? (DBE_VALUE | DBE_LOG | DBE_ALARM) : 0;
    case F_NORD:
    case F_BIT:     // mbb*Direct bits change with the value
    case F_STORE:   // RVAL, A..L, OVAL change with processing; static fields never post
        return recordMask & (DBE_VALUE | DBE_LOG);
    default:
        return 0;
    }
}

/**
 * @brief Called from record processing (through onRecordUpdate): only marks the
 *        matching subscriptions pending and wakes the event task.
 *
 * Nothing is sent here, so a slow client never delays record processing.
 */
void CACircuit::notify(const std::string& record, uint16_t eventMask)
{
    bool any = false;
    {
        pva::osal::LockGuard lock(*stateMutex_);
        for(std::map<uint32_t, Channel>::iterator c = channels_.begin(); c != channels_.end(); ++c)
        {
            if(c->second.info.record != record)
                continue;
            const uint16_t events = channelEvents(c->second.info.field, eventMask);
            if(events == 0)
                continue;
            for(std::map<uint32_t, Subscription>::iterator s = c->second.subs.begin();
                s != c->second.subs.end(); ++s)
            {
                if((events & s->second.mask) == 0)
                    continue;   // not an event this subscription asked for
                s->second.pending |= events;
                any = true;
            }
        }
    }
    if(any)
        wake_->signal();
}

// ---- Sending ---------------------------------------------------------------

/**
 * @brief Send one message (header and payload, padded to 8 bytes) under the
 *        send mutex.
 *
 * @return false when the connection failed
 */
bool CACircuit::send(const Header& h, const uint8_t* payload, uint32_t payloadSize)
{
    uint8_t head[kExtendedHeaderSize];
    Header hh = h;
    hh.payloadSize = payloadSize;
    const uint16_t minor = peerMinor_.load();
    const std::size_t headLen = encodeHeader(hh, minor == 0 ? kMinorVersion : minor, head);
    if(headLen == 0)
        return false;

    pva::osal::LockGuard lock(*sendMutex_);
    const uint8_t* parts[2] = { head, payload };
    const std::size_t sizes[2] = { headLen, payloadSize };
    for(int p = 0; p < 2; ++p)
    {
        std::size_t done = 0;
        while(done < sizes[p])
        {
            const int n = socket_->send(parts[p] + done, sizes[p] - done);
            if(n <= 0)
            {
                dead_.store(true);
                socket_->shutdown();
                return false;
            }
            done += static_cast<std::size_t>(n);
        }
    }
    return true;
}

/**
 * @brief CA_PROTO_ERROR: the failed request's header, then the message text.
 */
void CACircuit::sendError(const Header& request, uint32_t cid, uint32_t eca,
                          const char* message)
{
    /* Payload: the request's 16-byte header, then the message text. */
    std::vector<uint8_t> payload;
    Header copy = request;
    if(needsExtendedHeader(copy))      // keep the copy in the standard form
    {
        copy.payloadSize = 0;
        copy.dataCount = 0;
    }
    appendHeader(payload, copy);
    payload.insert(payload.end(), message, message + std::strlen(message) + 1);
    payload.resize(pad8(static_cast<uint32_t>(payload.size())), 0);
    send(makeHeader(CMD_ERROR, 0, 0, 0, cid, eca), &payload[0],
         static_cast<uint32_t>(payload.size()));
}

// ---- Receive task -----------------------------------------------------------

/**
 * @brief The receive task: read requests, split them into messages (the
 *        extended header for large ones) and handle each, until the client goes
 *        or the server stops.
 */
void CACircuit::receiveLoop()
{
    std::vector<uint8_t> buf;
    std::vector<uint8_t> chunk(kReceiveChunk);   // on the heap: RTOS stacks are small
    const uint32_t maxPayload = server_.config().maxArrayBytes;

    while(!stopping_.load() && !dead_.load())
    {
        const int n = socket_->receive(&chunk[0], chunk.size());
        if(n <= 0)
            break;
        buf.insert(buf.end(), chunk.begin(), chunk.begin() + n);

        std::size_t pos = 0;
        while(true)
        {
            Header h;
            const int used = decodeHeader(&buf[0] + pos, buf.size() - pos, h,
                                          peerMinor_.load(), maxPayload, false);
            if(used == DECODE_NEED_MORE)
                break;
            if(used < 0)
            {
                PVA_LOG(LogLevel::WARN, "CA: bad message header (%d) from client; closing circuit", used);
                dead_.store(true);
                break;
            }
            if(buf.size() - pos < static_cast<std::size_t>(used) + h.payloadSize)
                break;   // wait for the rest of the payload
            const uint8_t* payload = &buf[0] + pos + used;
            pos += static_cast<std::size_t>(used) + h.payloadSize;
            if(!handle(h, payload))
            {
                dead_.store(true);
                break;
            }
        }
        if(dead_.load())
            break;
        buf.erase(buf.begin(), buf.begin() + static_cast<std::ptrdiff_t>(pos));
    }

    dead_.store(true);
    stopping_.store(true);
    wake_->signal();
    receiveDone_.store(true);
}

/** @brief One request from the client, dispatched by its command code. */
bool CACircuit::handle(const Header& h, const uint8_t* payload)
{
    switch(h.command)
    {
    case CMD_VERSION:
        if(h.dataCount != 0)
            peerMinor_ = static_cast<uint16_t>(h.dataCount < kMinorVersion ? h.dataCount : kMinorVersion);
        server_.trace("circuit %u: client version 4.%u", id_, (unsigned)h.dataCount);
        return true;
    case CMD_HOST_NAME:
    case CMD_CLIENT_NAME:
    {
        char name[kMaxNameLength] = {};   // traced below even when not read
        if(!namesLocked_ && readPayloadString(payload, h.payloadSize, name, sizeof name))
        {
            pva::osal::LockGuard lock(*stateMutex_);
            (h.command == CMD_HOST_NAME ? hostName_ : userName_) = name;
        }
        server_.trace("circuit %u: %s %s", id_,
                      h.command == CMD_HOST_NAME ? "host" : "user", name);
        return true;
    }
    case CMD_CREATE_CHAN:    onCreateChannel(h, payload); return true;
    case CMD_READ_NOTIFY:    onRead(h, CMD_READ_NOTIFY);  return true;
    case CMD_READ:           onRead(h, CMD_READ);         return true;
    case CMD_WRITE:          onWrite(h, payload, false);  return true;
    case CMD_WRITE_NOTIFY:   onWrite(h, payload, true);   return true;
    case CMD_EVENT_ADD:      onEventAdd(h, payload);      return true;
    case CMD_EVENT_CANCEL:   onEventCancel(h);            return true;
    case CMD_CLEAR_CHANNEL:  onClearChannel(h);           return true;
    case CMD_SEARCH:         onSearch(h, payload);        return true;
    case CMD_ECHO:
        return send(makeHeader(CMD_ECHO, 0, 0, 0, 0, 0), 0, 0);
    case CMD_READ_SYNC:
        return send(makeHeader(CMD_READ_SYNC, 0, 0, 0, 0, 0), 0, 0);
    case CMD_EVENTS_OFF:
    {
        pva::osal::LockGuard lock(*stateMutex_);
        eventsOn_ = false;
        return true;
    }
    case CMD_EVENTS_ON:
    {
        {
            pva::osal::LockGuard lock(*stateMutex_);
            eventsOn_ = true;
        }
        wake_->signal();
        return true;
    }
    default:
        sendError(h, 0, ECA_INTERNAL, "unsupported request");
        return true;
    }
}

/**
 * @brief Copy the channel with server id `sid`.
 *
 * @return false when there is none
 */
bool CACircuit::findChannel(uint32_t sid, Channel& out)
{
    pva::osal::LockGuard lock(*stateMutex_);
    std::map<uint32_t, Channel>::iterator it = channels_.find(sid);
    if(it == channels_.end())
        return false;
    out = it->second;
    return true;
}

/**
 * @brief The channel name is "RECORD" or "RECORD.FIELD"; CARecordView decides
 *        how that field is served (type, element count, writable).
 */
void CACircuit::onCreateChannel(const Header& h, const uint8_t* payload)
{
    const uint32_t cid = h.parameter1;
    if(peerMinor_ == 0 && h.parameter2 != 0)
        peerMinor_ = static_cast<uint16_t>(h.parameter2 < kMinorVersion ? h.parameter2 : kMinorVersion);
    namesLocked_ = true;

    char name[kMaxNameLength];
    ChannelInfo info;
    if(!readPayloadString(payload, h.payloadSize, name, sizeof name) ||
       !view_.describe(name, info))
    {
        server_.trace("circuit %u: create channel cid %u failed", id_, cid);
        send(makeHeader(CMD_CREATE_CH_FAIL, 0, 0, 0, cid, 0), 0, 0);
        return;
    }
    {
        std::string user, host;
        {
            pva::osal::LockGuard lock(*stateMutex_);
            user = userName_;
            host = hostName_;
        }
        view_.applyAccessSecurity(name, info, user, host);
    }
    server_.trace("circuit %u: create channel %s cid %u", id_, name, cid);

    uint32_t sid;
    {
        pva::osal::LockGuard lock(*stateMutex_);
        do { sid = nextSid_++; } while(sid == 0 || channels_.count(sid) != 0);
        Channel& c = channels_[sid];
        c.cid = cid;
        c.name = name;
        c.info = info;
    }
    send(makeHeader(CMD_ACCESS_RIGHTS, 0, 0, 0, cid, info.rights), 0, 0);
    send(makeHeader(CMD_CREATE_CHAN, 0, info.nativeType, info.maxCount, cid, sid), 0, 0);
    server_.trace("circuit %u: channel %s connected (sid %u)", id_, name, sid);
}

/**
 * @brief One circuit for the shell's casr: client, user, host, channels and
 *        subscriptions.
 */
void CACircuit::report(int level, unsigned index, std::string& out) const
{
    pva::osal::LockGuard lock(*stateMutex_);
    std::size_t subs = 0;
    for(std::map<uint32_t, Channel>::const_iterator c = channels_.begin(); c != channels_.end(); ++c)
        subs += c->second.subs.size();
    char line[256];
    std::snprintf(line, sizeof line, "  circuit %u: %s@%s CA 4.%u, %u channel(s), %u subscription(s)%s\n",
                  index, userName_.empty() ? "?" : userName_.c_str(),
                  hostName_.empty() ? "?" : hostName_.c_str(), (unsigned)peerMinor_.load(),
                  (unsigned)channels_.size(), (unsigned)subs, dead_.load() ? " (closing)" : "");
    out += line;
    if(level < 1)
        return;
    for(std::map<uint32_t, Channel>::const_iterator c = channels_.begin(); c != channels_.end(); ++c)
    {
        std::snprintf(line, sizeof line, "    %-40s sid %u cid %u, %u subscription(s)\n",
                      c->second.name.c_str(), c->first, c->second.cid,
                      (unsigned)c->second.subs.size());
        out += line;
    }
}

/**
 * @brief A get: take a snapshot of the record (under its lock) and encode it in
 *        the DBR type the client asked for (CADbr.cpp converts as EPICS does).
 */
void CACircuit::onRead(const Header& h, uint16_t replyCommand)
{
    const uint32_t sid = h.parameter1, ioid = h.parameter2;
    Channel ch;
    if(!findChannel(sid, ch))
    {
        sendError(h, 0, ECA_BADCHID, "read: unknown channel");
        return;
    }

    uint32_t status = ECA_NORMAL;
    if(!dbrReadable(h.dataType))
        status = ECA_BADTYPE;
    else if((ch.info.rights & kAccessRead) == 0)
        status = ECA_NORDACCESS;
    else if(h.dataCount > ch.info.maxCount ||
            (h.dataCount == 0 && peerMinor_ < kMinorDynamicArray))
        status = ECA_BADCOUNT;

    DbrSource src;
    if(status == ECA_NORMAL)
        status = view_.read(ch.info, src);
    const uint32_t count = (status == ECA_NORMAL) ? view_.replyCount(ch.info, src, h.dataCount)
                                                  : (h.dataCount != 0 ? h.dataCount : 1);
    const uint16_t type = dbrReadable(h.dataType) ? h.dataType : static_cast<uint16_t>(DBR_DOUBLE);
    const uint32_t size = dbrPayloadSize(type, count);
    if(status == ECA_NORMAL && size > server_.config().maxArrayBytes)
        status = ECA_TOLARGE;

    std::vector<uint8_t> payload(size > 0 ? size : 8, 0);
    if(status == ECA_NORMAL)
        status = encodeDbr(type, src, count, &payload[0]);
    if(status != ECA_NORMAL)
        std::memset(&payload[0], 0, payload.size());

    if(replyCommand == CMD_READ && status != ECA_NORMAL)
    {
        sendError(h, ch.cid, status, "read failed");
        return;
    }
    const uint32_t p1 = (replyCommand == CMD_READ) ? sid : status;
    send(makeHeader(replyCommand, 0, h.dataType, count, p1, ioid), &payload[0], size);
}

/**
 * @brief A put: decode the value, put it into the record (which processes it)
 *        and, for WRITE_NOTIFY, answer with the outcome once processing is
 *        done.
 */
void CACircuit::onWrite(const Header& h, const uint8_t* payload, bool notify)
{
    const uint32_t sid = h.parameter1, ioid = h.parameter2;
    Channel ch;
    uint32_t status;
    if(!findChannel(sid, ch))
    {
        sendError(h, 0, ECA_BADCHID, "write: unknown channel");
        return;
    }
    if((ch.info.rights & kAccessWrite) == 0)
        status = ECA_NOWTACCESS;
    else if(h.dataCount > ch.info.maxCount)
        status = ECA_BADCOUNT;   // more elements than the record holds (NELM): refused, nothing written
    else
        status = view_.write(ch.info, h.dataType, h.dataCount, payload, h.payloadSize);


    if(notify)
        send(makeHeader(CMD_WRITE_NOTIFY, 0, h.dataType, h.dataCount, status, ioid), 0, 0);
    else if(status != ECA_NORMAL)
        sendError(h, ch.cid, status, "write failed");
}

/**
 * @brief A subscription with its event mask (DBE_VALUE, DBE_LOG, DBE_ALARM,
 *        DBE_PROPERTY).
 *
 * The first update is sent at once, as EPICS does.
 */
void CACircuit::onEventAdd(const Header& h, const uint8_t* payload)
{
    const uint32_t sid = h.parameter1, subId = h.parameter2;
    Channel ch;
    if(!findChannel(sid, ch))
    {
        sendError(h, 0, ECA_BADCHID, "subscribe: unknown channel");
        return;
    }
    if(!dbrReadable(h.dataType))
    {
        sendError(h, ch.cid, ECA_BADTYPE, "subscribe: bad DBR type");
        return;
    }
    if(h.dataCount > ch.info.maxCount ||
       (h.dataCount == 0 && peerMinor_ < kMinorDynamicArray))
    {
        sendError(h, ch.cid, ECA_BADCOUNT, "subscribe: bad element count");
        return;
    }
    if((ch.info.rights & kAccessRead) == 0)
    {
        sendError(h, ch.cid, ECA_NORDACCESS, "subscribe: no read access");
        return;
    }

    Subscription sub;
    sub.type = h.dataType;
    sub.count = h.dataCount;
    sub.mask = (h.payloadSize >= 14) ? load16(payload + 12) : (DBE_VALUE | DBE_ALARM);
    sub.pending = 0;
    {
        pva::osal::LockGuard lock(*stateMutex_);
        std::map<uint32_t, Channel>::iterator it = channels_.find(sid);
        if(it == channels_.end())
            return;
        it->second.subs[subId] = sub;
    }
    sendEvent(sid, subId, ch.info, sub);   // the current value, at once
}

/**
 * @brief EVENT_CANCEL: remove the subscription and confirm with an EVENT_ADD
 *        without payload, the final reply libca waits for.
 */
void CACircuit::onEventCancel(const Header& h)
{
    const uint32_t sid = h.parameter1, subId = h.parameter2;
    bool found = false;
    {
        pva::osal::LockGuard lock(*stateMutex_);
        std::map<uint32_t, Channel>::iterator it = channels_.find(sid);
        if(it != channels_.end())
            found = it->second.subs.erase(subId) != 0;
    }
    if(!found)
        return;
    /* The final reply: EVENT_ADD with no payload (libca releases the
     * subscription on it). */
    send(makeHeader(CMD_EVENT_ADD, 0, h.dataType, h.dataCount, sid, subId), 0, 0);
}

/** @brief CLEAR_CHANNEL: forget the channel and its monitors, and confirm. */
void CACircuit::onClearChannel(const Header& h)
{
    const uint32_t sid = h.parameter1, cid = h.parameter2;
    {
        pva::osal::LockGuard lock(*stateMutex_);
        channels_.erase(sid);
    }
    send(makeHeader(CMD_CLEAR_CHANNEL, 0, 0, 0, sid, cid), 0, 0);
}

/**
 * @brief A name search over TCP (CA 4.12, used with EPICS_CA_NAME_SERVERS).
 */
void CACircuit::onSearch(const Header& h, const uint8_t* payload)
{
    /* Name search over TCP (CA 4.12, EPICS_CA_NAME_SERVERS). */
    char name[kMaxNameLength];
    ChannelInfo info;
    if(readPayloadString(payload, h.payloadSize, name, sizeof name) &&
       view_.describe(name, info))
    {
        uint8_t version[8] = {};
        store16(version, kMinorVersion);
        send(makeHeader(CMD_SEARCH, 0, server_.tcpPort(), 0, 0xFFFFFFFFu, h.parameter1),
             version, 8);
    }
    else if(h.dataType == kDoReply)
    {
        send(makeHeader(CMD_NOT_FOUND, 0, kDoReply, h.dataCount, h.parameter1, h.parameter2), 0, 0);
    }
}

// ---- Event task --------------------------------------------------------------

/**
 * @brief Send one monitor update: read the channel now and encode it in the
 *        monitor's DBR type and count.
 */
void CACircuit::sendEvent(uint32_t sid, uint32_t subId, const ChannelInfo& info,
                          const Subscription& sub)
{
    DbrSource src;
    uint32_t status = view_.read(info, src);

    /* At least one element, so a monitor update never has an empty payload
     * (which would read as the end of the subscription). */
    uint32_t count = (status == ECA_NORMAL) ? view_.replyCount(info, src, sub.count) : sub.count;
    if(count == 0)
        count = 1;
    const uint32_t size = dbrPayloadSize(sub.type, count);
    if(status == ECA_NORMAL && size > server_.config().maxArrayBytes)
        status = ECA_TOLARGE;
    std::vector<uint8_t> payload(size, 0);
    if(status == ECA_NORMAL)
        status = encodeDbr(sub.type, src, count, &payload[0]);
    if(status != ECA_NORMAL)
        std::memset(&payload[0], 0, payload.size());

    {
        pva::osal::LockGuard lock(*stateMutex_);
        std::map<uint32_t, Channel>::iterator c = channels_.find(sid);
        if(c == channels_.end() || c->second.subs.count(subId) == 0)
            return;   // cancelled meanwhile: no update after the final reply
    }
    send(makeHeader(CMD_EVENT_ADD, 0, sub.type, count, status, subId), &payload[0], size);
}

/**
 * @brief The circuit's event task: for each pending subscription, read the
 *        record's present state and send one update.
 *
 * Several changes between two sends give one update with the latest value (no
 * backlog).
 */
void CACircuit::eventLoop()
{
    std::vector<Work> work;
    while(true)
    {
        wake_->wait();
        if(stopping_.load())
            break;

        work.clear();
        {
            pva::osal::LockGuard lock(*stateMutex_);
            if(!eventsOn_)
                continue;
            for(std::map<uint32_t, Channel>::iterator c = channels_.begin(); c != channels_.end(); ++c)
            {
                for(std::map<uint32_t, Subscription>::iterator s = c->second.subs.begin();
                    s != c->second.subs.end(); ++s)
                {
                    if(s->second.pending == 0)
                        continue;
                    s->second.pending = 0;
                    Work w;
                    w.sid = c->first;
                    w.subId = s->first;
                    w.info = c->second.info;
                    w.sub = s->second;
                    work.push_back(w);
                }
            }
        }
        for(std::size_t i = 0; i < work.size() && !stopping_.load(); ++i)
            sendEvent(work[i].sid, work[i].subId, work[i].info, work[i].sub);
    }
}

// ===========================================================================
// Server
// ===========================================================================

/**
 * @brief A server for the records of `database`, processed through `ioc`;
 *        start() opens the sockets.
 */
CAServer::CAServer(PVDatabase& database, PARASIOC& ioc, const CAServerConfig& config)
    : view_(database, ioc), config_(config), running_(false),
      trace_(false), tcpPort_(config.serverPort), udp_(0), listener_(0), udpTask_(0), beaconTask_(0), acceptTask_(0),
      udpSendMutex_(pva::osal::createMutex()),
      circuitsMutex_(pva::osal::createMutex()), circuits_()
{
}

/** @brief Stops the server and frees its mutexes. */
CAServer::~CAServer()
{
    stop();
    delete udpSendMutex_;
    delete circuitsMutex_;
}

/**
 * @brief Open the UDP search port (shared with other IOCs) and the TCP port
 *        (the configured one or, if another IOC has it, one the OS picks,
 *        announced in replies and beacons, as RSRV does), then start the UDP,
 *        beacon and accept tasks.
 */
bool CAServer::start()
{
    if(running_.load())
        return true;

    udp_ = pva::osal::createUdpSocket();
    if(udp_ == 0 || !udp_->bind(config_.serverPort))
    {
        PVA_LOG(LogLevel::ERROR, "CA: cannot bind UDP port %u", (unsigned)config_.serverPort);
        stop();
        return false;
    }
    udp_->setBroadcastEnabled(true);

    /* TCP: the configured port, or (another IOC has it) one the OS picks,
     * announced in search replies and beacons, as EPICS rsrv does. The UDP
     * search port above is shared between IOCs. */
    listener_ = pva::osal::listenTcp(config_.serverPort, 16, tcpPort_);
    if(listener_ == 0)
    {
        PVA_LOG(LogLevel::ERROR, "CA: cannot listen on TCP port %u", (unsigned)config_.serverPort);
        stop();
        return false;
    }
    if(tcpPort_ != config_.serverPort)
        PVA_LOG(LogLevel::WARN, "CA: TCP port %u is in use (another IOC?); serving on port %u",
                (unsigned)config_.serverPort, (unsigned)tcpPort_);

    running_.store(true);
    udpTask_    = pva::osal::createTask([this]() { udpLoop(); },    "CAudp",    PARAS_CA_TASK_STACK_BYTES, pva::osal::kPriorityNetworkLow);
    beaconTask_ = pva::osal::createTask([this]() { beaconLoop(); }, "CAbeacon", PARAS_CA_TASK_STACK_BYTES, pva::osal::kPriorityNetworkLow);
    acceptTask_ = pva::osal::createTask([this]() { acceptLoop(); }, "CAaccept", PARAS_CA_TASK_STACK_BYTES, pva::osal::kPriorityNetworkLow);
    if(udpTask_ == 0 || beaconTask_ == 0 || acceptTask_ == 0 ||
       !udpTask_->start() || !beaconTask_->start() || !acceptTask_->start())
    {
        PVA_LOG(LogLevel::ERROR, "CA: cannot start server tasks");
        stop();
        return false;
    }
    PVA_LOG(LogLevel::INFO, "CA server: UDP search port %u, TCP port %u",
            (unsigned)config_.serverPort, (unsigned)tcpPort_);
    return true;
}

/**
 * @brief Stop the tasks.
 *
 * On FreeRTOS accept() and UDP receive block for ever, so the server runs for
 * the IOC's lifetime; elsewhere they wake every 200 ms and see the stop.
 */
void CAServer::stop()
{
#if OSAL_TARGET_OS == OSAL_OS_FREERTOS
    /* FreeRTOS OSAL: accept() and UDP receive block with portMAX_DELAY, so
     * those tasks cannot be joined, and closing a FreeRTOS+TCP socket under
     * a blocked task is unsafe. The server runs for the IOC's lifetime. */
    if(running_.load())
        PVA_LOG(LogLevel::WARN, "CA: stop() is not supported on FreeRTOS; the server keeps running");
    return;
#endif
    /* Every task polls running_ (accept and UDP receive wake every 200 ms
     * on Linux, RTEMS and uC/OS-III), so no socket needs to be shut down
     * under them. */
    running_.store(false);
    if(acceptTask_ != 0) { acceptTask_->join(); delete acceptTask_; acceptTask_ = 0; }
    if(udpTask_ != 0)    { udpTask_->join();    delete udpTask_;    udpTask_ = 0; }
    if(beaconTask_ != 0) { beaconTask_->join(); delete beaconTask_; beaconTask_ = 0; }
    reapCircuits(true);
    if(listener_ != 0) { listener_->close(); delete listener_; listener_ = 0; }
    if(udp_ != 0)      { udp_->close();      delete udp_;      udp_ = 0; }
}

std::string CAServer::report(int level) const
{
    std::string out;
    char line[160];
    std::snprintf(line, sizeof line, "CA server: UDP port %u, TCP port %u, %s, %u circuit(s) of %u, trace %s\n",
                  (unsigned)config_.serverPort, (unsigned)tcpPort_, running_.load() ? "running" : "stopped",
                  circuitCount(), config_.maxCircuits, trace_.load() ? "on" : "off");
    out += line;
    pva::osal::LockGuard lock(*circuitsMutex_);
    for(std::size_t i = 0; i < circuits_.size(); ++i)
        circuits_[i]->report(level, static_cast<unsigned>(i + 1), out);
    return out;
}

/**
 * @brief A time-stamped trace line (searches, connections, channel creations)
 *        when the shell's catrace 1 is on.
 */
void CAServer::trace(const char* format, ...) const
{
    if(!trace_.load())
        return;
    char text[400];
    va_list args;
    va_start(args, format);
    std::vsnprintf(text, sizeof text, format, args);
    va_end(args);
    /* WARN, not INFO: tracing is switched on deliberately (catrace 1) and
     * must print with the default build log level (WARN). */
    pva::osal::TimeStamp now;
    if(pva::osal::getCurrentTime(now))
        PVA_LOG(LogLevel::WARN, "CA trace %lld.%03u %s", (long long)now.secondsPastEpoch,
                (unsigned)(now.nanoseconds / 1000000u), text);
    else
        PVA_LOG(LogLevel::WARN, "CA trace - %s", text);
}

/** @brief Number of open client connections. */
unsigned CAServer::circuitCount() const
{
    pva::osal::LockGuard lock(*circuitsMutex_);
    return static_cast<unsigned>(circuits_.size());
}

void CAServer::onRecordUpdate(const std::string& name, uint16_t eventMask)
{
    if(eventMask == 0)
        return;
    pva::osal::LockGuard lock(*circuitsMutex_);
    for(std::size_t i = 0; i < circuits_.size(); ++i)
        circuits_[i]->notify(name, eventMask);
}

/**
 * @brief Send a datagram, one at a time (search replies and beacons share the
 *        socket).
 */
void CAServer::sendUdp(const uint8_t* data, std::size_t len, const char* address, uint16_t port)
{
    pva::osal::LockGuard lock(*udpSendMutex_);
    udp_->sendTo(data, len, address, port);
}

/**
 * @brief The UDP task: answer searches for names this IOC has, until the server
 *        stops.
 */
void CAServer::udpLoop()
{
    uint8_t buf[2048];
    char address[64];
    while(running_.load())
    {
        uint16_t port = 0;
        const int n = udp_->receiveFrom(buf, sizeof buf, address, sizeof address, port);
        if(n > 0)
            handleDatagram(buf, static_cast<std::size_t>(n), address, port);
    }
}

/**
 * @brief A UDP datagram may hold several searches; all answers for it go back
 *        in one reply datagram.
 */
void CAServer::handleDatagram(const uint8_t* data, std::size_t len,
                              const char* address, uint16_t port)
{
    std::vector<uint8_t> reply;
    std::size_t pos = 0;
    while(pos < len)
    {
        Header h;
        const int used = decodeHeader(data + pos, len - pos, h, 0, 0x4000, false);
        if(used <= 0 || pos + static_cast<std::size_t>(used) + h.payloadSize > len)
            break;   // truncated or malformed datagram: ignore the rest
        const uint8_t* payload = data + pos + used;
        pos += static_cast<std::size_t>(used) + h.payloadSize;

        if(h.command != CMD_SEARCH)
            continue;   // VERSION and anything else need no reply

        char name[kMaxNameLength];
        ChannelInfo info;
        const bool found = readPayloadString(payload, h.payloadSize, name, sizeof name) &&
                           view_.describe(name, info);
        if(reply.empty() && (found || h.dataType == kDoReply))
            appendHeader(reply, makeHeader(CMD_VERSION, 0, 0, kMinorVersion, 0, 0));
        trace("search %s from %s:%u: %s", name, address, (unsigned)port,
              found ? "found, replying" : (h.dataType == kDoReply ? "not found, NOT_FOUND" : "not found"));
        if(found)
        {
            /* Data type = our TCP port; p1 0xFFFFFFFF = "use the sender's
             * address"; p2 = the client's search ID; payload = our minor. */
            appendHeader(reply, makeHeader(CMD_SEARCH, 8, tcpPort_, 0,
                                           0xFFFFFFFFu, h.parameter1));
            uint8_t version[8] = {};
            store16(version, kMinorVersion);
            reply.insert(reply.end(), version, version + 8);
        }
        else if(h.dataType == kDoReply)
        {
            appendHeader(reply, makeHeader(CMD_NOT_FOUND, 0, kDoReply, h.dataCount,
                                           h.parameter1, h.parameter2));
        }
    }
    if(!reply.empty())
        sendUdp(&reply[0], reply.size(), address, port);
}

/**
 * @brief Beacons as RSRV sends them: the first at once, then the interval
 *        doubles from 20 ms up to 15 s, so clients see a new or restarted IOC
 *        at once.
 *
 * Closed circuits are freed here too.
 */
void CAServer::beaconLoop()
{
    uint32_t beaconId = 0;
    unsigned interval = kBeaconFirstMs;
    unsigned waited = interval;   // first beacon at once
    unsigned sinceReap = 0;
    while(running_.load())
    {
        /* Free closed circuits here, not only on the next accept(): on
         * FreeRTOS accept() blocks until a client connects. */
        if(sinceReap >= kReapEveryMs)
        {
            reapCircuits(false);
            sinceReap = 0;
        }
        if(waited >= interval)
        {
            /* Data type = minor version, count = TCP port, p1 = beacon ID,
             * p2 = 0 (the receiver substitutes the sender's address). */
            uint8_t msg[kHeaderSize];
            encodeHeader(makeHeader(CMD_RSRV_IS_UP, 0, kMinorVersion, tcpPort_,
                                    beaconId++, 0), 0, msg);
            for(std::size_t i = 0; i < config_.beaconAddresses.size(); ++i)
                sendUdp(msg, sizeof msg, config_.beaconAddresses[i].c_str(), config_.beaconPort);
            waited = 0;
            if(interval < kBeaconMaxMs)
                interval = (interval * 2 < kBeaconMaxMs) ? interval * 2 : kBeaconMaxMs;
        }
        const unsigned step = (interval - waited < 100u) ? interval - waited : 100u;
        pva::osal::sleepMilliseconds(step);
        waited += step;
        sinceReap += step;
    }
}

/**
 * @brief Accept clients.
 *
 * Each gets a send timeout of 5 s (a stalled client cannot block the IOC) and
 * its circuit is put in the list before its tasks run, so no update is missed.
 */
void CAServer::acceptLoop()
{
    while(running_.load())
    {
        /* Linux, RTEMS, uC/OS-III: wakes every 200 ms; FreeRTOS: blocks. */
        pva::osal::ITcpSocket* client = listener_->accept();
        reapCircuits(false);
        if(client == 0)
            continue;
        if(!running_.load() || circuitCount() >= config_.maxCircuits)
        {
            PVA_LOG(LogLevel::WARN, "CA: refusing client, %u circuits open", circuitCount());
            client->close();
            delete client;
            continue;
        }
        client->setSendTimeoutMilliseconds(5000);   // a stalled client cannot block forever
        CACircuit* circuit = new CACircuit(*this, client);
        static unsigned nextId = 0;
        circuit->setId(++nextId);
        trace("circuit %u: TCP connection accepted", nextId);
        {
            /* In the list before its tasks run, so no update is missed. */
            pva::osal::LockGuard lock(*circuitsMutex_);
            circuits_.push_back(circuit);
        }
        if(!circuit->start())
            circuit->shutdown();   // reaped on the next pass
        circuit->setReady();       // only now may the reaper join its tasks
    }
}

/**
 * @brief Free the circuits whose client went away (their tasks have ended).
 */
void CAServer::reapCircuits(bool all)
{
    std::vector<CACircuit*> done;
    {
        pva::osal::LockGuard lock(*circuitsMutex_);
        std::vector<CACircuit*> keep;
        for(std::size_t i = 0; i < circuits_.size(); ++i)
        {
            /* Only circuits whose receive task has ended, so join() cannot
             * block (a FreeRTOS receive may outlive shutdown()). */
            if(all || (circuits_[i]->dead() && circuits_[i]->finished()))
                done.push_back(circuits_[i]);
            else
                keep.push_back(circuits_[i]);
        }
        circuits_.swap(keep);
    }
    for(std::size_t i = 0; i < done.size(); ++i)
    {
        done[i]->shutdown();
        done[i]->join();
        delete done[i];
    }
}

} // namespace ca
} // namespace paras
