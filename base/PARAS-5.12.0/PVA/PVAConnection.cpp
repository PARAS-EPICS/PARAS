// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file PVAConnection.cpp
 * @brief One pvAccess TCP connection to a client, server side.
 *
 * The protocol, as this file implements it:
 *
 *   handshake    we send SET_BYTE_ORDER and CONNECTION_VALIDATION (buffer
 *                sizes, offered authentication); the client answers with
 *                its choice ("anonymous", "ca", or x509 over TLS); we send
 *                CONNECTION_VALIDATED
 *   channels     CREATE_CHANNEL (a PV name -> a server channel id),
 *                DESTROY_CHANNEL
 *   operations   each uses a request id chosen by the client and has two
 *                phases: INIT (the client sends a pvRequest, we answer with
 *                the type, the "introspection") then the data exchange:
 *                  GET      value(s) of the fields asked for
 *                  PUT      client sends values; PUT_GET too
 *                  MONITOR  we send updates until the client cancels
 *                  RPC      arguments in, a result structure out
 *   liveness     ECHO both ways; a silent peer is dropped
 *
 * Every message has an 8-byte header: magic 0xCA, version, flags (byte
 * order, segmented, from server), command, then the 32-bit payload size.
 * Values are sent as changed-bits (BitSet) plus those fields only, so an
 * update carries just what changed.
 */
#include "PVAConnection.h"
#include "Spva/SpvaBuild.h"

#include "OSALAtomic.h"
#include "PVAProtocol.h"
#include "PVALog.h"
#include "PVARpc.h"
#include "PVAWire.h"
#include "PVASearchRequest.h"
#include "OSAL/OSALMutex.h"
#include "OSAL/OSALTask.h"
#include <errno.h>

#include <stdio.h>
#include <string.h>
#include <cstdlib>
#include <cstring>

/**
 * @brief Payload of the server's own echo probes.
 *
 * A client that answers a probe mirrors it, so an echo carrying exactly this
 * payload is the answer to our probe; any other echo from the client is the
 * client's own liveness probe and must be answered (pvAccess clients send one
 * every 15 s and drop the connection when it goes unanswered).
 */
static const uint8_t kServerEchoTag[4] = { 'P', 'R', 'A', 'S' };

#include <cmath>
#include <algorithm>
#include <map>

static constexpr int ECHO_TIMEOUT_SECONDS = 15;
static constexpr unsigned MAX_UNANSWERED_ECHOES = 3;

/**
 * @brief Upper bound on one blocking send.
 *
 * A peer that stops reading for longer than this is treated as lost (see
 * markStreamBroken()).
 */
static constexpr int SEND_TIMEOUT_MILLISECONDS = 2000;

/* Stack for each connection's monitor sender task (used on the RTOS targets;
 * Linux threads use the platform default, so Linux never tests this size).
 * It runs sendMonitorEvent(): value serialization, logging (printf) and the
 * TCP send path. 8 KB was too small on the ZynqMP A53 (FPU context, 64-bit
 * frames): the task ran past its stack into the heap and the board died
 * later inside free() (4.10.7). Check `tasks` and size this per target. */
#ifndef PARAS_MONITOR_SENDER_STACK_BYTES
#define PARAS_MONITOR_SENDER_STACK_BYTES (32u * 1024u)
#endif

// ---- Process-wide monitor registry ----
// Maps (connection, channel, request) to the connection's MonitorOutbox so
// that an update produced anywhere in the process (scanner, IOC shell, a PUT
// on another connection) can reach every subscribed client.
//
// Locking rules:
//   - The registry mutex protects only the vector below. While holding it,
//     code may call MonitorOutbox::post()/forget() (which take the outbox's
//     own short lock) but must never send on a socket.
//   - Publishers therefore never dereference a PVAConnection. They hold a
//     shared_ptr to the outbox, which stays valid even if the connection is
//     being destroyed concurrently; a closed outbox ignores posts.
//   - Lock order: registry mutex -> outbox mutex. Never the reverse.
// ============================================================================
namespace
{
/**
 * @brief One active monitor in the process-wide registry: which connection and
 *        request it belongs to, the outbox its updates go to, and the channel
 *        it watches.
 */
struct MonitorRegistration
{
    const PVAConnection* owner;  ///< identity only; never dereferenced
    std::shared_ptr<MonitorOutbox> outbox;
    std::string channelName;
    MonitorKey key;              ///< (server channel ID, request ID)
};

/**
 * @brief The process-wide list of active monitors, searched by the record
 *        publishers on every update.
 *
 * Guarded by monitorRegistryMutex().
 */
std::vector<MonitorRegistration>& monitorRegistry()
{
    /* Intentionally never destroyed: detached connection threads may still
     * unregister while static destructors run at process exit. */
    static std::vector<MonitorRegistration>* registry =
        new std::vector<MonitorRegistration>();
    return *registry;
}

/**
 * @brief The mutex of the monitor registry (and of lastPublished()).
 *
 * Taken before any outbox mutex, never after.
 */
pva::osal::IMutex& monitorRegistryMutex()
{
    /* C++11 guarantees thread-safe initialization of function-local statics. */
    static pva::osal::IMutex* mutex = pva::osal::createMutex();
    return *mutex;
}

/**
 * @brief Remove the registrations of `owner` that match `predicate`, then make
 *        the outbox forget them.
 *
 * The two steps are deliberately separate: forget() may wait for an in-flight
 * send (bounded by the socket send timeout), and that wait must not happen
 * under the process-wide registry lock. Once removed from the registry no new
 * post can reach the monitor, so after forget() returns nothing more is sent
 * for it.
 */
template<typename Predicate>
/**
 * @brief The monitor registry: every active subscription of every connection,
 *        so a record update (publishMonitorUpdate) can find its subscribers.
 */
void unregisterMonitorsIf(const PVAConnection* owner, Predicate predicate)
{
    std::vector<std::pair<std::shared_ptr<MonitorOutbox>, MonitorKey> > removed;
    {
        pva::osal::LockGuard lock(monitorRegistryMutex());
        std::vector<MonitorRegistration>& registry = monitorRegistry();
        std::vector<MonitorRegistration>::iterator keep = registry.begin();
        for(std::vector<MonitorRegistration>::iterator it = registry.begin();
            it != registry.end(); ++it)
        {
            if(it->owner == owner && predicate(*it))
            {
                removed.push_back(std::make_pair(it->outbox, it->key));
                continue;
            }
            if(keep != it)
                *keep = std::move(*it);
            ++keep;
        }
        registry.erase(keep, registry.end());
    }

    for(std::size_t i = 0; i < removed.size(); ++i)
        removed[i].first->forget(removed[i].second);
}

/**
 * @brief Remove one monitor (a DESTROY_REQUEST or CANCEL of it); its outbox
 *        forgets any update not yet sent.
 */
void unregisterMonitor(const PVAConnection* owner,
                       uint32_t serverChannelID,
                       uint32_t requestID)
{
    unregisterMonitorsIf(owner, [&](const MonitorRegistration& r)
    {
        return r.key.serverChannelID == serverChannelID &&
               r.key.requestID == requestID;
    });
}

/** @brief Remove every monitor of one channel (DESTROY_CHANNEL). */
void unregisterChannelMonitors(const PVAConnection* owner,
                               uint32_t serverChannelID)
{
    unregisterMonitorsIf(owner, [&](const MonitorRegistration& r)
    {
        return r.key.serverChannelID == serverChannelID;
    });
}

/** @brief Remove every monitor of a connection (the connection is closing). */
void unregisterAllMonitors(const PVAConnection* owner)
{
    unregisterMonitorsIf(owner, [](const MonitorRegistration&) { return true; });
}
}

/**
 * @brief One client connection.
 *
 * Channel ids the server hands out start at 0x07050301; byte order is
 * little-endian until the handshake says otherwise.
 */
PVAConnection::PVAConnection(
    pva::osal::ITcpSocket* socket,
    PVDatabase& db,
    IProcessVariable& service)
    : endian(Endian::Little),
      socket_(socket),
      sendMutex_(pva::osal::createRecursiveMutex()),
      database(db),
      pvService(service),
      endianNegotiated(false),
      connState(ConnectionState::CONNECTED),
      echoPending(false),
      unansweredEchoes(0),
      nextServerChannelID(0x07050301),
      streamBroken_(false),
      monitorOutbox_(std::make_shared<MonitorOutbox>()),
      monitorSender_(nullptr)
{
    std::memset(searchGuid_, 0, sizeof(searchGuid_));
    searchTcpPort_ = 5075;
    if(socket_ != nullptr)
    {
        socket_->setReceiveTimeoutSeconds(ECHO_TIMEOUT_SECONDS);
        socket_->setSendTimeoutMilliseconds(SEND_TIMEOUT_MILLISECONDS);
    }
}

/**
 * @brief Shutdown order matters: leave the monitor registry first, so no new
 *        updates reach the outbox, then close the outbox and join the sender
 *        task, and only then destroy the send mutex.
 */
PVAConnection::~PVAConnection()
{
    /* Order matters: stop new posts reaching the outbox, release the sender
     * task, and wait for it to finish before the send mutex (and, in the
     * caller, the socket) is destroyed. */
    unregisterAllMonitors(this);
    closing_ = true;                 // a paused sender stops waiting
    monitorOutbox_->close();
    if(monitorSender_ != nullptr)
    {
        monitorSender_->join();
        delete monitorSender_;
        monitorSender_ = nullptr;
    }

    delete sendMutex_;
    sendMutex_ = nullptr;
    PVA_LOG(LogLevel::DEBUG, "MONITOR REGISTRY CLEANUP: connection=%p\n",
            static_cast<void*>(this));
}

// ----------------------------------------------------------------------------
// Monitor delivery
// ----------------------------------------------------------------------------

std::size_t PVAConnection::monitorRegistrationCount(
        const PVAConnection* connection,
        const std::string& channelName,
        uint32_t requestID)
{
    pva::osal::LockGuard lock(monitorRegistryMutex());
    std::size_t count = 0;
    const std::vector<MonitorRegistration>& registry = monitorRegistry();
    for(std::vector<MonitorRegistration>::const_iterator it = registry.begin();
        it != registry.end(); ++it)
    {
        if(it->owner == connection && it->channelName == channelName &&
           it->key.requestID == requestID)
            ++count;
    }
    return count;
}

/**
 * @brief Number of monitors registered by all connections (tests and
 *        diagnostics).
 */
std::size_t PVAConnection::monitorRegistrationTotal()
{
    pva::osal::LockGuard lock(monitorRegistryMutex());
    return monitorRegistry().size();
}

bool PVAConnection::monitorDeliveryIdle() const
{
    return monitorOutbox_->idle();
}

namespace {
/**
 * @brief The flag behind setPublishOwnPuts() / publishOwnPuts(); process-wide,
 *        on by default.
 */
pva::osal::Atomic<bool>& publishOwnPutsFlag()
{
    static pva::osal::Atomic<bool> flag(true);
    return flag;
}
}

void PVAConnection::setPublishOwnPuts(bool publish)
{
    publishOwnPutsFlag().store(publish);
}

/**
 * @brief Whether a put on a PVA connection publishes the changed record to PVA
 *        monitors (setPublishOwnPuts()).
 */
bool PVAConnection::publishOwnPuts()
{
    return publishOwnPutsFlag().load();
}

namespace
{
/**
 * @brief The value last queued for each monitored channel, so an update carries
 *        only the fields that changed since (as QSRV does), not the whole
 *        structure: display, control and valueAlarm go once, then only on
 *        change.
 *
 * Kept only while the channel has subscribers; guarded by
 * monitorRegistryMutex().
 */
struct LastPublished
{
    const TypeDef* type;
    PVValue value;
};

/**
 * @brief The leaf bits of `field` (writeGenericPVValue walks structures and
 *        writes the leaves whose bit is set; a structure's own bit would make
 *        the client expect the whole structure).
 */
void markLeaves(const TypeDef::Field* field, BitSet& changed)
{
    if(field == nullptr)
        return;
    if(field->type != PVATypeCode::Struct)
    {
        changed.set(field->offset);
        return;
    }
    for(const auto& child : field->children)
        markLeaves(child.get(), changed);
}

/**
 * @brief The value last queued per monitored channel name (see LastPublished).
 *
 * Guarded by monitorRegistryMutex(); never destroyed, as the registry.
 */
std::map<std::string, LastPublished>& lastPublished()
{
    static std::map<std::string, LastPublished>* last = new std::map<std::string, LastPublished>();
    return *last;
}
} // namespace

/**
 * @brief Called for every record update.
 *
 * Works out which fields changed since the value last published for this
 * channel (so only those are sent), then queues the update for every
 * subscriber.
 */
void PVAConnection::publishMonitorUpdate(
        const std::string& channelName,
        const TypeDef& type,
        const PVValue& value,
        uint64_t sequence)
{
    BitSet changed;
    bool haveLast = false;
    {
        pva::osal::LockGuard lock(monitorRegistryMutex());
        std::map<std::string, LastPublished>::const_iterator last = lastPublished().find(channelName);
        if(last != lastPublished().end() && last->second.type == &type)
            haveLast = Serialization::buildDiffBitSet(type, last->second.value, value, changed);
    }
    /* First update since the channel got subscribers, or a new type: the
     * full set. */
    if(!haveLast && !Serialization::buildChangedBitSet(type, changed))
        return;
    /* An event is a value or alarm event: `value` is always in it, changed
     * or not (MDEL -1 posts an unchanged value), as QSRV marks it. */
    if(const TypeDef::Field* v = type.find("value"))
        markLeaves(v, changed);
    publishMonitorUpdate(channelName, type, value, changed, sequence);
}

/**
 * @brief The same with the changed fields already known.
 *
 * Only queues: each subscriber's sender task does the socket I/O.
 */
void PVAConnection::publishMonitorUpdate(
        const std::string& channelName,
        const TypeDef& type,
        const PVValue& value,
        const BitSet& changed,
        uint64_t sequence)
{
    /* Only queue here; each subscriber's own sender task does the I/O. */
    pva::osal::LockGuard lock(monitorRegistryMutex());
    const std::vector<MonitorRegistration>& registry = monitorRegistry();
    bool subscribed = false;
    for(std::vector<MonitorRegistration>::const_iterator it = registry.begin();
        it != registry.end(); ++it)
        if(it->channelName == channelName)
            subscribed = true;
    if(!subscribed)
    {
        lastPublished().erase(channelName);
        return;
    }
    LastPublished& last = lastPublished()[channelName];
    last.type = &type;
    last.value = value;
    for(std::vector<MonitorRegistration>::const_iterator it = registry.begin();
        it != registry.end(); ++it)
    {
        if(it->channelName != channelName)
            continue;
        PVA_LOG(LogLevel::DEBUG,
                "MONITOR QUEUE: PV=%s request=0x%08X seq=%llu\n",
                channelName.c_str(), it->key.requestID,
                static_cast<unsigned long long>(sequence));
        it->outbox->post(it->key, type, value, changed, sequence);
    }
}

/**
 * @brief Start this connection's monitor sender task, once, at network
 *        priority.
 */
bool PVAConnection::startMonitorSender()
{
    if(monitorSender_ != nullptr)
        return true;

    /* Never run a sender on an outbox whose wake-up events could not be
     * created: next() would have nothing to block on. */
    if(!monitorOutbox_->valid())
        return false;

    monitorSender_ = pva::osal::createTask(
        [this]() { monitorSenderLoop(); },
        "PVAMonitorTx",
        PARAS_MONITOR_SENDER_STACK_BYTES, pva::osal::kPriorityNetwork);
    if(monitorSender_ == nullptr)
        return false;
    if(!monitorSender_->start())
    {
        delete monitorSender_;
        monitorSender_ = nullptr;
        return false;
    }
    return true;
}

/**
 * @brief Each connection has its own sender task for monitor updates: record
 *        processing only queues the update (MonitorOutbox) and returns, so one
 *        slow client never slows down the IOC or the other clients.
 */
void PVAConnection::monitorSenderLoop()
{
    MonitorOutbox::Update update;
    while(monitorOutbox_->next(update))
    {
#if PARAS_PROTO_SPVA
        /* Certificate status not GOOD: the update waits (later ones for the
         * same monitor merge in the outbox meanwhile). */
        while(gate_ && gate_->paused() && !gate_->closed() && !closing_.load() && !streamBroken_.load())
            pva::osal::sleepMilliseconds(100);
#endif
        const bool sent = sendMonitorEvent(*update.type, update.value,
                                           update.changed, update.key.requestID, update.overrun);
        if(!sent)
        {
            /* sendAll() has already marked the stream broken. Stop
             * accepting updates; the receive thread exits and the
             * destructor removes this connection's registrations. */
            PVA_LOG(LogLevel::WARN,
                    "MONITOR: delivery failed for request=0x%08X; "
                    "closing connection\n", update.key.requestID);
            monitorOutbox_->close();
        }
        monitorOutbox_->finished();
        update.value = PVValue();
    }

    PVA_LOG(LogLevel::DEBUG,
            "MONITOR sender exiting: connection=%p stack high-water=%u bytes\n",
            static_cast<void*>(this), pva::osal::currentTaskStackHighWaterBytes());
}

/**
 * @brief The TCP stream can no longer be trusted (a send failed or timed out,
 *        possibly half-way through a message): record why, and shut the socket
 *        down so the receive loop ends and the connection closes.
 */
void PVAConnection::markStreamBroken()
{
    /* A partial frame may already be on the wire, so the stream can never be
     * reused. shutdown() (not close()) is used because this may run on the
     * monitor sender task while the receive thread still owns the socket. */
    if(closeReason_ == nullptr)
        closeReason_ = "send failed (TCP send error, or nothing could be sent for 2 s)";
    streamBroken_ = true;
    if(socket_ != nullptr)
        socket_->shutdown();
}

/**
 * @brief SET_BYTE_ORDER, the first message of every connection: the server
 *        sends little-endian and lets the client choose its own.
 */
bool PVAConnection::sendByteOrder()
{
    pva::osal::LockGuard frameLock(*sendMutex_);

    const uint8_t msg[] =
    {
        0xCA, 0x02, 0x41, 0x02,
        0x00, 0x00, 0x00, 0x00
    };

    if(!sendAll(msg, sizeof(msg)))
        return false;

    /*
     * Byte order selected for this connection.
     */
    endian = Endian::Little;

    endianNegotiated = true;

    PVA_LOG(LogLevel::DEBUG,"PVA connection endian = LITTLE\n");

    return true;
}

/**
 * @brief CONNECTION_VALIDATION request: our buffer sizes and the authentication
 *        methods we accept, in increasing priority ("anonymous", "ca", and
 *        "x509" when the client showed a verified certificate over TLS).
 */
bool PVAConnection::sendValidationRequest()
{
    pva::osal::LockGuard frameLock(*sendMutex_);

#if PARAS_PROTO_SPVA
    /* SPVA (spec 5.2): on a TLS connection whose client presented a verified
     * certificate, "x509" is offered too; it needs no auth data. The list is
     * in increasing priority: PVXS (and pvAccessCPP) clients take the last
     * method they can use, so "x509" goes last ("ca" stays before it for
     * old clients that only know "ca" and "anonymous"). */
    if(peer_.isTLS && peer_.hasCertificate)
    {
        uint8_t buffer[64];
        BufferWriter out(buffer, sizeof(buffer));
        pvawire::writeLE32(out, 0x10000);          // receive buffer size
        pvawire::writeLE16(out, 0x7FFF);           // introspection registry size
        pvawire::writeSize(out, 3);
        pvawire::writeString(out, "anonymous");
        pvawire::writeString(out, "ca");
        pvawire::writeString(out, "x509");
        return sendFrame(CMD_CONNECTION_VALIDATION, buffer, out.position());
    }
#endif

    const uint8_t msg[] =
    {
        0xCA, 0x02, 0x40, 0x01,

        // payload length = 20
        0x14, 0x00, 0x00, 0x00,

        0x00, 0x00, 0x01, 0x00,
        0xFF, 0x7F,

        0x02,

        0x09,
        'a','n','o','n','y','m','o','u','s',

        0x02,
        'c','a'
    };


    return sendAll(msg, sizeof(msg));
}

/**
 * @brief The client's CONNECTION_VALIDATION answer (at most 4 KiB): the method
 *        it chose and that method's data.
 *
 * With Secure PVA the choice is checked; a refused one gets
 * CONNECTION_VALIDATED with an error status (so the client sees why) and the
 * connection closes.
 */
bool PVAConnection::receiveValidationResponse()
{
    uint8_t header[8];

    if(!recvAll(header, sizeof(header)))
        return false;

    PVA_LOG(LogLevel::DEBUG,"RX Validation Response Header:\n");

    for(size_t i = 0; i < sizeof(header); ++i)
        PVA_LOG(LogLevel::DEBUG,"%02X ", header[i]);

    PVA_LOG(LogLevel::DEBUG,"\n");

    if(header[0] != 0xCA)
    {
        PVA_LOG(LogLevel::DEBUG,"Invalid PVA magic\n");
        return false;
    }

    if(header[3] != 0x01)
    {
        PVA_LOG(LogLevel::DEBUG,"Expected CMD_CONNECTION_VALIDATION, got 0x%02X\n",
               header[3]);

        return false;
    }

    const uint32_t payloadSize = messageSize(header);

    PVA_LOG(LogLevel::DEBUG,"Validation response payload = %u bytes\n",
           payloadSize);

    uint8_t payload[4096];

    if(payloadSize > sizeof(payload))
        return false;

    if(!recvAll(payload, payloadSize))
        return false;

    PVA_LOG(LogLevel::DEBUG,"RX Validation Response Payload:\n");

    for(uint32_t i = 0; i < payloadSize; ++i)
        PVA_LOG(LogLevel::DEBUG,"%02X ", payload[i]);

    PVA_LOG(LogLevel::DEBUG,"\n");

    std::string error;
    if(!readValidationReply(payload, payloadSize, error))
    {
        /* CONNECTION_VALIDATED with an error status, then the connection
         * closes: the client sees why. */
        PVA_LOG(LogLevel::WARN, "PVA: client %s refused: %s\n",
                peer_.peer.c_str(), error.c_str());
        closeReason_ = "client authentication refused";
        uint8_t buffer[512];
        BufferWriter out(buffer, sizeof(buffer));
        pvawire::writeStatus(out, pvawire::STATUS_ERROR, error);
        sendFrame(CMD_CONNECTION_VALIDATED, buffer, out.position());
        return false;
    }
    /* TLS sessions are the secure (gateway) path: who came in is logged at
     * the default level, like the session-closed line, for audit. */
    if(peer_.isTLS)
        PVA_LOG(LogLevel::WARN, "SPVA: client authenticated: %s\n", peer_.describe().c_str());
    else
        PVA_LOG(LogLevel::INFO, "PVA: client authenticated: %s\n", peer_.describe().c_str());

    return true;
}

/**
 * @brief CONNECTION_VALIDATION from the client (every build: access security needs
 * the "ca" user and host in plain PVA too):
 *   int receiveBufferSize, short introspectionRegistrySize, short qos,
 *   string method, auth data (a pvData field with its type; for "ca" a
 *   structure {string user, string host}, for "x509" and "anonymous" none).
 * Same reading as PVXS (serverconn.cpp handle_CONNECTION_VALIDATION).
 */
bool PVAConnection::readValidationReply(const uint8_t* payload, uint32_t payloadSize,
                                        std::string& error)
{
    BufferReader in(payload, payloadSize);
    uint32_t bufferSize = 0;
    uint16_t registrySize = 0;
    uint16_t qos = 0;
    std::string method;
    if(!pvawire::readLE32(in, bufferSize) || !pvawire::readLE16(in, registrySize) ||
       !pvawire::readLE16(in, qos) || !pvawire::readString(in, method))
    {
        /* Accepted as before (the plain server never read this reply):
         * a client that names no method gets the least, anonymous. */
        peer_.method = "anonymous";
        peer_.account = "anonymous";
        peer_.authority.clear();
        return true;
    }
    PVValue auth;
    const bool haveAuth = in.remaining() > 0 && pvawire::readFieldWithType(in, introspection_, auth);

    if(method == "x509")
    {
        /* Only a certificate verified in this connection's TLS handshake
         * authenticates x509 (spec 6.1); the auth data is empty. */
        if(!peer_.isTLS || !peer_.hasCertificate)
        {
            error = "x509 authentication needs a TLS connection with a client certificate";
            return false;
        }
        peer_.method = "x509";            // account and authority: from the certificate
        return true;
    }

    peer_.authority.clear();              // spec 11.1: x509 only
    const PVValue::Node* user = haveAuth ? auth.find("user") : nullptr;
    if(method == "ca" && user != nullptr && user->kind == PVValue::Kind::String &&
       !user->stringValue.empty())
    {
        peer_.method = "ca";
        peer_.account = user->stringValue;
        const PVValue::Node* host = auth.find("host");
        peer_.host = (host != nullptr && host->kind == PVValue::Kind::String) ? host->stringValue : std::string();
    }
    else
    {
        peer_.method = "anonymous";
        peer_.account = "anonymous";
    }
    return true;
}

/**
 * @brief Access security (IOC/AccessSecurity.h) for this client on a channel:
 *        empty when reading (write false) or writing is allowed, else the
 *        refusal text for the request's status.
 *
 * The user is the account of the "ca" or "x509" method (none for anonymous);
 * the host is the one a "ca" client gave, else the client's address. PVA
 * channels are records (their VAL, level 0) and group PVs.
 */
std::string PVAConnection::accessRefusal(const std::string& channel, bool write) const
{
    const std::string user = peer_.method == "anonymous" ? std::string() : peer_.account;
    const std::string host = !peer_.host.empty() ? peer_.host : peer_.peer;
    const int access = pvService.access(channel, "VAL", user, host);
    if(access >= (write ? 2 : 1))
        return std::string();
    return write ? "Put not permitted (access security)" : "Get not permitted (access security)";
}

/**
 * @brief Send a whole frame or nothing.
 *
 * A short send breaks the stream for good (a partial frame may be on the wire),
 * so the connection is shut down.
 */
bool PVAConnection::sendAll(const uint8_t* data,
                            size_t len)
{
    pva::osal::LockGuard lock(*sendMutex_);

    if(streamBroken_)
        return false;

    size_t sent = 0;
    while(sent < len)
    {
        int n = socket_->send(data + sent, len - sent);
        if(n <= 0)
        {
            markStreamBroken();
            return false;
        }
        sent += static_cast<size_t>(n);
    }

    return true;
}

/** @brief Receive exactly len bytes, or fail. */
bool PVAConnection::recvAll(uint8_t* data,
                            size_t len)
{
    size_t received = 0;

    while(received < len)
    {
        int n = socket_->receive(
            data + received,
            len - received);

        if(n <= 0)
            return false;

        received += static_cast<size_t>(n);
    }

    return true;
}


/**
 * @brief Wait for the next 8-byte header.
 *
 * A receive timeout is not an error: it is when the connection sends an echo to
 * check the peer is still there.
 */
PVAConnection::RecvHeaderResult
PVAConnection::recvHeaderTimed(uint8_t* header)
{
    size_t received = 0;

    while(received < 8)
    {
        int n = socket_->receive(
            header + received,
            8 - received);

        if(n > 0)
        {
            received += static_cast<size_t>(n);
            continue;
        }

        if(n < 0 &&
           (errno == EAGAIN ||
            errno == EWOULDBLOCK) &&
           received == 0)
        {
            return RecvHeaderResult::Timeout;
        }

        return RecvHeaderResult::Error;
    }

    return RecvHeaderResult::Ok;
}

/**
 * @brief The connection handshake, in order: SET_BYTE_ORDER,
 *        CONNECTION_VALIDATION request, the client's response,
 *        CONNECTION_VALIDATED.
 *
 * Held under the send mutex so no other frame can come in between.
 */
bool PVAConnection::handshake()
{
    pva::osal::LockGuard frameLock(*sendMutex_);

    PVA_LOG(LogLevel::INFO,"\n===== PVA TCP Handshake =====\n");

    if(!sendByteOrder())
    {
        PVA_LOG(LogLevel::DEBUG,"Failed to send byte order\n");
        return false;
    }

    if(!sendValidationRequest())
    {
        PVA_LOG(LogLevel::DEBUG,"Failed to send validation request\n");
        return false;
    }

    if(!receiveValidationResponse())
    {
        PVA_LOG(LogLevel::DEBUG,"Failed to receive validation response\n");
        return false;
    }

    /*
     * Connection Validated.
     *
     * Status = OK (-1 special encoding)
     *
     * CA 02 40 09
     * 01 00 00 00
     * FF
     */

    uint8_t validated[] =
    {
        0xCA, 0x02, 0x40, 0x09,
        0x01, 0x00, 0x00, 0x00,
        0xFF
    };

    if(!sendAll(validated, sizeof(validated)))
        return false;



    connState = ConnectionState::RESPONSIVE;
    echoPending = false;
    unansweredEchoes = 0;

    PVA_LOG(LogLevel::INFO,"===== PVA TCP Handshake Complete =====\n");

    return true;
    return true;
}

bool PVAConnection::requestIdInUse(uint32_t requestID) const
{
    for(std::unordered_map<uint32_t, ChannelContext>::const_iterator it =
            channels.begin(); it != channels.end(); ++it)
    {
        if(it->second.monitors.count(requestID) != 0 ||
           it->second.requests.count(requestID) != 0)
            return true;
    }
    return false;
}

/**
 * @brief The channel with this server channel ID on this connection.
 *
 * @return null when the client has no such channel (it was never created, or was destroyed)
 */
ChannelContext* PVAConnection::findChannel(
    uint32_t serverChannelID)
{
    auto it = channels.find(serverChannelID);

    if(it == channels.end())
        return nullptr;

    return &it->second;
}

/**
 * @brief Look each requested name up in the database; answer with a channel id
 *        and status for each (a client may create several channels in one
 *        message).
 *
 * Unknown names get an error status.
 */
bool PVAConnection::handleCreateChannel(
    const uint8_t* payload,
    uint32_t payloadSize)
{
    BufferReader reader(
        payload,
        payloadSize);
    reader.setByteOrder(endian);

    uint16_t channelCount;


    if(!Serialization::read(reader,
                                channelCount,
                                endian))
            return false;


    if(channelCount == 0)
        return false;

    for(uint16_t i = 0;
        i < channelCount;
        ++i)
    {
        uint32_t clientID;



        if(!Serialization::read(reader, clientID,endian))
            return false;
        std::string name;

        if(!Serialization::readString(reader,name))
            return false;

        PVA_LOG(LogLevel::DEBUG,"\n===== CREATE CHANNEL =====\n");

        PVA_LOG(LogLevel::DEBUG,"Client Channel ID : 0x%08X\n",
               clientID);

        PVA_LOG(LogLevel::DEBUG,"Channel Name      : %s\n",
               name.c_str());

        if(!database.exists(name) && name != PVA_SERVER_CHANNEL &&
           RpcServiceRegistry::find(name) == 0)
        {
            PVA_LOG(LogLevel::DEBUG,"PV NOT FOUND: %s\n",
                   name.c_str());

            continue;
        }

        /*
                 * Allocate a unique server channel ID.
                 *
                 * Start with 0x07050301.
                 * Increment for every new channel.
                 */
                uint32_t serverID =nextServerChannelID++ ;


                /*
                 * Create channel context.
                 */
                ChannelContext context;

                context.clientChannelID = clientID;
                context.serverChannelID = serverID;
                /* An alias is served under its record's own name, so
                 * GET/PUT/MONITOR meet the record's updates. */
                context.channelName = database.canonicalName(name);
                context.state = ChannelState::CONNECTED;
                /*
                 * Store:
                 *
                 * serverID -> ChannelContext
                 */
                channels[serverID] = context;

                PVA_LOG(LogLevel::INFO,"Server Channel ID  : 0x%08X\n",
                       serverID);

        /*
         * Respond immediately.
         */
        if(!sendCreateChannelResponse(
                clientID,serverID))
        {
        	PVA_LOG(LogLevel::DEBUG,"CREATE_CHANNEL response NOT sent\n");
        	return false;
        }

        PVA_LOG(LogLevel::DEBUG,"CREATE_CHANNEL response sent\n");
    }

    return true;
}



/**
 * @brief Read and dispatch one complete PVA message.
 *
 * The header determines the exact payload length; a timeout is treated as an
 * idle period and triggers the protocol echo/responsiveness mechanism rather
 * than a partial decode.
 */
bool PVAConnection::receiveNextMessage()
{
#if PARAS_PROTO_SPVA
    if(gate_ && !held_.empty() && !gate_->paused())
        return replayHeldMessage();
#endif
    uint8_t header[8];
    PVA_LOG(LogLevel::DEBUG,"\n===== receiveNextMessage() ENTER =====\n");

    /*
     * -----------------------------------------------------------
     * Idle / responsiveness handling (Figure 1).
     *
     * recvHeaderTimed() returns Timeout when SO_RCVTIMEO elapses
     * with nothing having arrived yet. Spec: "If there is no send
     * operation otherwise called within a predetermined period of
     * time ... an echo message MUST be sent ... An echo message
     * MUST be periodically sent until a response is received or
     * the connection is reported to be lost."
     * -----------------------------------------------------------
     */
    for(;;)
    {
        RecvHeaderResult result = recvHeaderTimed(header);

        if(result == RecvHeaderResult::Ok)
            break;

        if(result == RecvHeaderResult::Error)
        {
            PVA_LOG(LogLevel::DEBUG,"recvAll() FAILED while waiting for next message\n");
            if(closeReason_ == nullptr)
            {
                closeReason_ = "receive ended (client closed the connection, or TCP reset/error)";
                closedByPeer_ = true;
            }
            connState = ConnectionState::DISCONNECTED;
            return false;
        }

#if PARAS_PROTO_SPVA
        /* A paused session that may go on again: do its held requests. */
        if(gate_ && !held_.empty() && !gate_->paused())
            return replayHeldMessage();
#endif

        /*
         * Timeout: nothing received in ECHO_TIMEOUT_SECONDS.
         */
        if(unansweredEchoes >= MAX_UNANSWERED_ECHOES)
        {
            PVA_LOG(LogLevel::DEBUG,"No echo response after %u probes; "
                   "connection reported lost\n",
                   unansweredEchoes);
            closeReason_ = "client silent: no reply to 3 echo probes";

            connState = ConnectionState::DISCONNECTED;
            return false;
        }

        PVA_LOG(LogLevel::DEBUG,"Idle for %ds; sending Echo probe (%u/%u)\n",
               ECHO_TIMEOUT_SECONDS,
               unansweredEchoes + 1,
               MAX_UNANSWERED_ECHOES);

        connState = ConnectionState::UNRESPONSIVE;
        echoPending = true;
        ++unansweredEchoes;

        if(!sendEchoRequest())
        {
            PVA_LOG(LogLevel::DEBUG,"Failed to send Echo probe\n");
            if(closeReason_ == nullptr)
                closeReason_ = "sending an echo probe failed";
            connState = ConnectionState::DISCONNECTED;
            return false;
        }

        /* loop back and wait again */
    }

    /*
     * Something arrived -- the silence streak that was driving the
     * probe counter is over, regardless of what command this turns
     * out to be. (ConnectionState itself only moves back to
     * RESPONSIVE on an actual Echo reply, per Figure 1's
     * "echo_response_received" edge -- see handleEcho().)
     */
    unansweredEchoes = 0;




    PVA_LOG(LogLevel::DEBUG,"\n");
    PVA_LOG(LogLevel::DEBUG,"\n===== PVA MESSAGE =====\n");

    for(int i = 0; i < 8; ++i)
        PVA_LOG(LogLevel::DEBUG,"%02X ", header[i]);

    PVA_LOG(LogLevel::DEBUG,"\n");
    /* Each message declares its own byte order in flags bit 7. A big-endian
     * client may send big-endian messages; decode this message (size and
     * payload) in the order it declares. Replies are always little-endian,
     * as announced in SET_BYTE_ORDER, and say so in their headers. */
    uint8_t command = header[3];
    lastCommand_ = command;
    endian = (header[2] & 0x80) ? Endian::Big : Endian::Little;

    const uint32_t payloadSize = messageSize(header);

    PVA_LOG(LogLevel::DEBUG,"Command     : 0x%02X\n", command);
    PVA_LOG(LogLevel::DEBUG,"Payload size: %u\n", payloadSize);



    PVA_LOG(LogLevel::DEBUG,"RX NEXT HEADER: ");

    for(int i = 0; i < 8; ++i)
        PVA_LOG(LogLevel::DEBUG,"%02X ", header[i]);

    PVA_LOG(LogLevel::DEBUG,"\n");

    /* Sized to the message: images and long waveforms are far larger than
     * a fixed buffer. PVA_MAX_MESSAGE_BYTES bounds what a client can make
     * the server allocate. */
    if(payloadSize > PVA_MAX_MESSAGE_BYTES)
    {
        PVA_LOG(LogLevel::ERROR, "Message of %u bytes exceeds PVA_MAX_MESSAGE_BYTES\n", payloadSize);
        closeReason_ = "message larger than PVA_MAX_MESSAGE_BYTES";
        return false;
    }
    receiveBuffer_.resize(payloadSize);
    uint8_t* payload = receiveBuffer_.empty() ? nullptr : receiveBuffer_.data();

    if(!recvAll(payload, payloadSize))
    {
        if(closeReason_ == nullptr)
            closeReason_ = "receive ended in the middle of a message";
        connState = ConnectionState::DISCONNECTED;
        return false;
    }

    PVA_LOG(LogLevel::DEBUG,"\nFULL PAYLOAD RECEIVED:\n");

    for(uint32_t i = 0; i < payloadSize && i < 64; ++i)  // first 64 bytes only
        PVA_LOG(LogLevel::DEBUG,"%02X ", payload[i]);

    PVA_LOG(LogLevel::DEBUG,"\n");


#if PARAS_PROTO_SPVA
    /* Certificate status UNKNOWN (spec 8.4): keep the socket, hold the
     * request until the status is GOOD again. ECHO is still answered.
     * Once something is held, later messages queue behind it (order). */
    if(gate_ && command != CMD_ECHO && (gate_->paused() || !held_.empty()))
        return holdMessage(header, payload, payloadSize);
#endif
    return dispatchMessage(header, command, payload, payloadSize);
}

/**
 * @brief One complete message from the client, dispatched by its command byte.
 */
bool PVAConnection::dispatchMessage(const uint8_t* header, uint8_t command,
                                    const uint8_t* payload, uint32_t payloadSize)
{
    switch(command)
    {
        case CMD_CREATE_CHANNEL:
        	 PVA_LOG(LogLevel::INFO,"CREATE_CHANNEL\n");

        	    if (!handleCreateChannel(payload, payloadSize)) {
        	        PVA_LOG(LogLevel::DEBUG,"CREATE_CHANNEL processing failed\n");
        	        return false;
        	    }

        	    return true;

        case CMD_DESTROY_CHANNEL:
            PVA_LOG(LogLevel::INFO,"DESTROY_CHANNEL\n");
            return handleDestroyChannel(
                payload,
                payloadSize);

        case CMD_CANCEL_REQUEST:
            PVA_LOG(LogLevel::INFO,"CANCEL_REQUEST\n");
            return handleCancelRequest(
                payload,
                payloadSize);


        case CMD_GET:
            PVA_LOG(LogLevel::INFO,"GET\n");
            return handleGet(
                payload,
                payloadSize);

        case CMD_PUT:
            PVA_LOG(LogLevel::INFO,"PUT\n");
            return handlePut(
                payload,
                payloadSize);

        case CMD_ECHO:
            PVA_LOG(LogLevel::INFO,"ECHO\n");
            return handleEcho(
                payload,
                payloadSize);

        case CMD_DESTROY_REQUEST:
            PVA_LOG(LogLevel::INFO,"DESTROY\n");
            return handleGetDestroy(
                payload,
                payloadSize);
        case CMD_MONITOR:
            PVA_LOG(LogLevel::INFO, "MONITOR\n");
            return handleMonitor(
                payload,
                payloadSize);
        case CMD_GET_FIELD:
            return handleGetField(payload, payloadSize);

        case CMD_RPC:
            return handleRpc(payload, payloadSize);

        case CMD_PUT_GET:
            return handlePutGet(payload, payloadSize);

        case CMD_ARRAY:
            return handleArray(payload, payloadSize);

        case CMD_SEARCH:
            return handleSearch(header, payload, payloadSize);

        default:
            /* The payload has been consumed, so the stream stays in step.
             * Ignoring an unsupported command (for example MESSAGE or a
             * newer client's optional command) keeps the client connected
             * instead of dropping every channel it has open. */
            PVA_LOG(LogLevel::WARN, "Ignoring unsupported command 0x%02X (%u bytes)\n",
                    command, payloadSize);
            return true;
    }
}

#if PARAS_PROTO_SPVA
namespace {
/** @brief Bound on what a paused session holds before it is closed. */
constexpr std::size_t kMaxHeldMessages = 256;
constexpr std::size_t kMaxHeldBytes = 8u * 1024u * 1024u;
}

/**
 * @brief Secure PVA: while the client certificate's status is not GOOD (e.g.
 *        the status service has not answered yet), requests are held, up to 256
 *        messages or 8 MiB, then the connection is closed.
 */
bool PVAConnection::holdMessage(const uint8_t* header, const uint8_t* payload, uint32_t payloadSize)
{
    if(held_.size() >= kMaxHeldMessages || heldBytes_ + payloadSize > kMaxHeldBytes)
    {
        PVA_LOG(LogLevel::WARN, "SPVA: %s: too many requests while its certificate status is "
                "not GOOD; closing\n", peer_.describe().c_str());
        closeReason_ = "too many requests held while certificate status was not GOOD";
        return false;
    }
    if(held_.empty())
        PVA_LOG(LogLevel::WARN, "SPVA: %s: certificate status not GOOD, holding requests\n",
                peer_.describe().c_str());
    HeldMessage m;
    std::memcpy(m.header, header, sizeof(m.header));
    m.payload.assign(payload, payload + payloadSize);
    heldBytes_ += payloadSize;
    held_.push_back(std::move(m));
    return true;
}

/**
 * @brief Run the oldest held request once the certificate status is GOOD again.
 */
bool PVAConnection::replayHeldMessage()
{
    HeldMessage m = std::move(held_.front());
    held_.pop_front();
    heldBytes_ -= m.payload.size();
    if(held_.empty())
        PVA_LOG(LogLevel::INFO, "SPVA: %s: certificate status GOOD again, held requests done\n",
                peer_.describe().c_str());
    const uint8_t command = m.header[3];
    lastCommand_ = command;
    endian = (m.header[2] & 0x80) ? Endian::Big : Endian::Little;
    return dispatchMessage(m.header, command,
                           m.payload.empty() ? nullptr : m.payload.data(),
                           static_cast<uint32_t>(m.payload.size()));
}
#endif

/**
 * @brief DESTROY_CHANNEL: drop the channel, its requests and its monitor
 *        registrations, and confirm.
 */
bool PVAConnection::handleDestroyChannel(
    const uint8_t* payload,
    uint32_t payloadSize)
{
    PVA_LOG(LogLevel::INFO,"\n===== DESTROY CHANNEL =====\n");

    if(payload == nullptr ||
       payloadSize < 8)
        return false;

    BufferReader reader(
        payload,
        payloadSize);
    reader.setByteOrder(endian);

    uint32_t reqClientChannelID;
    uint32_t reqServerChannelID;

    if(!Serialization::read(
           reader,
           reqClientChannelID,
           endian))
        return false;

    if(!Serialization::read(
           reader,
           reqServerChannelID,
           endian))
        return false;

    PVA_LOG(LogLevel::INFO,"Client Channel ID : 0x%08X\n",
           reqClientChannelID);

    PVA_LOG(LogLevel::INFO,"Server Channel ID : 0x%08X\n",
           reqServerChannelID);

    ChannelContext* channel =
        findChannel(reqServerChannelID);

    bool ok =
        (channel != nullptr) &&
        (channel->state ==
             ChannelState::CONNECTED) &&
        (channel->clientChannelID ==
             reqClientChannelID);

    if(!ok)
    {
        PVA_LOG(LogLevel::DEBUG,"DESTROY_CHANNEL: no matching live channel\n");
    }
    else
    {
        PVA_LOG(LogLevel::INFO,"Destroying channel \"%s\"\n",
               channel->channelName.c_str());

        PVA_LOG(LogLevel::INFO,"Outstanding requests: %zu\n",
               channel->requests.size());

        /*
         * Channel DESTROYED also terminates every monitor attached to it.
         * Remove global registrations before erasing the channel context;
         * otherwise IOC scan/PUT updates could keep targeting a dead channel.
         */
        unregisterChannelMonitors(this, channel->serverChannelID);
        channel->monitors.clear();
        channel->monitorQueueSizes.clear();
        channel->state = ChannelState::DESTROYED;
        channel->requests.clear();

        /*
         * Remove from live channel table.
         */
        channels.erase(reqServerChannelID);
    }

    return sendDestroyChannelResponse(
        reqClientChannelID,
        reqServerChannelID,
        ok);
}

/** @brief The DESTROY_CHANNEL reply: both channel ids and the status. */
bool PVAConnection::sendDestroyChannelResponse(
    uint32_t clientChannelID,
    uint32_t serverChannelID,
    bool ok)
{
    pva::osal::LockGuard frameLock(*sendMutex_);

    uint8_t payload[64];

    BufferWriter out(
        payload,
        sizeof(payload));

    if(!Serialization::write(
           out,
           clientChannelID,
           Endian::Little))
        return false;

    if(!Serialization::write(
           out,
           serverChannelID,
           Endian::Little))
        return false;

    if(ok)
    {
        if(!out.writeU8(0xFF))
            return false;
    }
    else
    {
        if(!out.writeU8(0x02))
            return false;

        if(!Serialization::writeString(
               out,
               std::string("no such channel")))
            return false;

        if(!Serialization::writeString(
               out,
               std::string()))
            return false;
    }

    size_t payloadSize =
        out.position();

    uint8_t header[8];

    header[0] = 0xCA;
    header[1] = 0x02;
    header[2] = 0x40;
    header[3] = CMD_DESTROY_CHANNEL;

    header[4] =
        static_cast<uint8_t>(
            payloadSize & 0xFF);

    header[5] =
        static_cast<uint8_t>(
            (payloadSize >> 8) & 0xFF);

    header[6] =
        static_cast<uint8_t>(
            (payloadSize >> 16) & 0xFF);

    header[7] =
        static_cast<uint8_t>(
            (payloadSize >> 24) & 0xFF);

    PVA_LOG(LogLevel::DEBUG,"TX DESTROY_CHANNEL response (%s)\n",
           ok ? "OK" : "ERROR");

    if(!sendAll(
           header,
           sizeof(header)))
        return false;

    return sendAll(
        payload,
        payloadSize);
}


/** @brief The CREATE_CHANNEL reply: client id, our server id, OK status. */
bool PVAConnection::sendCreateChannelResponse(
    uint32_t clientChannelID,
    uint32_t serverChannelID)
{
    pva::osal::LockGuard frameLock(*sendMutex_);

    uint8_t payload[9];

    BufferWriter out(payload, sizeof(payload));

    /*
     * Client Channel ID - little endian
     */
    if(!Serialization::write(out,clientChannelID, Endian::Little))
            return false;


    /*
     * Server Channel ID - little endian
     */

    if(!Serialization::write(out, serverChannelID, Endian::Little))
          return false;

    /*
     * Status = OK
     */
    if(!out.writeU8(0xFF))
        return false;

    size_t payloadSize = out.position();

    /*
     * PVA header
     */
    uint8_t header[8];

    header[0] = 0xCA;
    header[1] = 0x02;
    header[2] = 0x40;
    header[3] = 0x07;

    header[4] =
        static_cast<uint8_t>(payloadSize & 0xFF);

    header[5] =
        static_cast<uint8_t>((payloadSize >> 8) & 0xFF);

    header[6] =
        static_cast<uint8_t>((payloadSize >> 16) & 0xFF);

    header[7] =
        static_cast<uint8_t>((payloadSize >> 24) & 0xFF);

    PVA_LOG(LogLevel::INFO,"\nTX CREATE_CHANNEL Response:\n");

    for(size_t i = 0; i < sizeof(header); ++i)
        PVA_LOG(LogLevel::DEBUG,"%02X ", header[i]);

    for(size_t i = 0; i < payloadSize; ++i)
        PVA_LOG(LogLevel::DEBUG,"%02X ", payload[i]);

    PVA_LOG(LogLevel::INFO,"\n");

    if(!sendAll(header, sizeof(header)))
        return false;

    if(!sendAll(payload, payloadSize))
        return false;
    PVA_LOG(LogLevel::INFO,"CREATE_CHANNEL response sent\n");

    PVA_LOG(LogLevel::DEBUG,"Waiting for next PVA message...\n");
    return true;
}


/**
 * @brief GET: on INIT parse the pvRequest (which fields, options) and answer
 *        with the type of the selected fields; later requests send the current
 *        values.
 */
bool PVAConnection::handleGet(const uint8_t* payload,
                              uint32_t payloadSize)
{
    pva::osal::LockGuard frameLock(*sendMutex_);

    PVA_LOG(LogLevel::INFO,"\n===== HANDLE GET =====\n");

    if(payload == nullptr)
        return false;

    /*
     * GET payload must contain:
     *
     *   4 bytes : server channel ID
     *   4 bytes : request ID
     *   1 byte  : GET subtype
     */
    if(payloadSize < 9)
    {
        PVA_LOG(LogLevel::DEBUG,"GET payload too small: %u\n",
               payloadSize);
        return false;
    }

    /*
     * Use BufferReader so the same serialization
     * endian convention is used everywhere.
     */
    BufferReader reader(payload, payloadSize);
    reader.setByteOrder(endian);

    uint32_t serverID;
    uint32_t requestID;




    if(!Serialization::readLE32(reader, serverID))
        return false;

    if(!Serialization::read(reader, requestID, endian))
        return false;

    uint8_t subtype;

    if(!reader.readU8(subtype))
        return false;

    PVA_LOG(LogLevel::INFO,"Server Channel ID : 0x%08X\n",
           serverID);

    PVA_LOG(LogLevel::INFO,"Request ID        : 0x%08X\n",
           requestID);

    PVA_LOG(LogLevel::INFO,"GET subtype       : 0x%02X\n",
           subtype);

    /*
     * Find channel.
     */
    ChannelContext* channel =
        findChannel(serverID);

    if(channel == nullptr)
    {
        PVA_LOG(LogLevel::DEBUG,"Unknown server channel: 0x%08X\n",
               serverID);
        /* A request for a channel this connection does not have (perhaps just
         * destroyed): refuse the request, keep the connection. */
        return sendRequestError(CMD_GET, requestID, subtype, "unknown channel");
    }

    PVA_LOG(LogLevel::INFO,"Channel Name      : %s\n",
           channel->channelName.c_str());

    /* A channel without a record (an RPC service) has no value to get. */
    if(!database.exists(channel->channelName))
        return sendRequestError(CMD_GET, requestID, subtype,
                                channel->channelName + " has no value (an RPC service: use RPC)");
    {
        const std::string refused = accessRefusal(channel->channelName, false);
        if(!refused.empty())
            return sendRequestError(CMD_GET, requestID, subtype, refused);
    }

    /*
     * -----------------------------------------
     * GET INIT
     * -----------------------------------------
     *
     * subtype = 0x08
     */
    if(subtype == 0x08)
    {
        PVA_LOG(LogLevel::INFO,"GET INIT\n");

        channel->requests[requestID] =
            RequestState::INIT;

        if(!sendGetInitResponse(
               serverID,
               requestID))
        {
            PVA_LOG(LogLevel::DEBUG,"Failed to send GET INIT response\n");

            channel->requests[requestID] =
                RequestState::DESTROYED;

            channel->requests.erase(requestID);

            return false;
        }

        channel->requests[requestID] =
            RequestState::READY;

        PVA_LOG(LogLevel::INFO,"GET INIT response sent; "
               "request 0x%08X is READY\n",
               requestID);

        return true;
    }
    /*
     * -----------------------------------------
     * GET VALUE
     * -----------------------------------------
     *
     * subtype = 0x00
     */
    /*
     * -----------------------------------------
     * GET VALUE
     * -----------------------------------------
     *
     * subtype = 0x00
     */
    if(subtype == 0x00)
    {
        PVA_LOG(LogLevel::INFO,"GET VALUE\n");

        /*
         * Find request.
         */
        auto reqIt =
            channel->requests.find(requestID);

        if(reqIt == channel->requests.end())
        {
            PVA_LOG(LogLevel::DEBUG,
                "GET VALUE rejected: "
                "unknown requestID=0x%08X\n",
                requestID);

            return false;
        }

        /*
         * Request must have completed GET INIT.
         */
        if(reqIt->second != RequestState::READY)
        {
            PVA_LOG(LogLevel::DEBUG,
                "GET VALUE rejected: "
                "requestID=0x%08X not READY\n",
                requestID);

            return false;
        }

        /*
         * Mark request busy.
         */
        reqIt->second =
            RequestState::REQUEST_IN_PROGRESS;

        /*
         * ---------------------------------------------------------
         * Read PV data under database lock.
         *
         * TypeDef is immutable after record construction, so we
         * keep a pointer to it.
         *
         * PVValue is mutable and therefore MUST be copied while
         * the database mutex is held.
         *
         * IMPORTANT:
         * Do NOT hold the database mutex while doing sendAll().
         * ---------------------------------------------------------
         */


        PVSnapshot snapshot;

        bool found =
            pvService.get(
                channel->channelName,
                snapshot);

        if(!found)
        {
            PVA_LOG(
                LogLevel::DEBUG,
                "GET VALUE: PV not found: %s\n",
                channel->channelName.c_str());

            reqIt->second = RequestState::READY;

            return false;
        }

        if(snapshot.type == 0)
        {
            PVA_LOG(
                LogLevel::DEBUG,
                "GET VALUE: invalid TypeDef\n");

            reqIt->second = RequestState::READY;

            return false;
        }


        /*
         * ---------------------------------------------------------
         * Database mutex has now been released.
         *
         * No database lock is held during this operation.
         * ---------------------------------------------------------
         */



        /*
         * Serialize and send response.
         */
        if(!sendGetValueResponse(
               *snapshot.type,
               snapshot.value,
               requestID))
        {
            PVA_LOG(LogLevel::DEBUG,
                "GET VALUE response failed\n");

            reqIt->second =
                RequestState::READY;

            return false;
        }

        /*
         * Request can be used again.
         */
        reqIt->second =
            RequestState::READY;

        PVA_LOG(LogLevel::INFO,
            "GET VALUE complete; "
            "request 0x%08X is READY\n",
            requestID);

        return true;
    }
    PVA_LOG(LogLevel::DEBUG,"Unknown GET subtype: 0x%02X\n",
           subtype);

    return false;
}

/**
 * @brief DESTROY_REQUEST: forget one request (GET, PUT, MONITOR ...) of a
 *        channel.
 */
bool PVAConnection::handleGetDestroy(
    const uint8_t* payload,
    uint32_t payloadSize)
{
    PVA_LOG(LogLevel::INFO,"\n===== HANDLE DESTROY REQUEST =====\n");

    if(payload == nullptr)
        return false;

    if(payloadSize != 8)
    {
        PVA_LOG(LogLevel::DEBUG,"Invalid DESTROY_REQUEST payload size: %u\n",
               payloadSize);
        return false;
    }

    BufferReader reader(
        payload,
        payloadSize);
    reader.setByteOrder(endian);

    uint32_t serverChannelID;
    uint32_t requestID;

    if(!Serialization::readLE32(
           reader,
           serverChannelID))
        return false;

    /* Request IDs follow the negotiated payload byte order. */
    if(!Serialization::read(reader, requestID, endian))
        return false;

    PVA_LOG(LogLevel::INFO,"Server Channel ID : 0x%08X\n",
           serverChannelID);

    PVA_LOG(LogLevel::INFO,"Request ID        : 0x%08X\n",
           requestID);

    ChannelContext* channel =
        findChannel(serverChannelID);

    if(channel == nullptr)
    {
        PVA_LOG(LogLevel::DEBUG,"Channel not found for DESTROY_REQUEST\n");

        /*
         * Do not kill the TCP connection.
         */
        return true;
    }

    std::unordered_map<uint32_t, RequestState>::iterator reqIt =
        channel->requests.find(requestID);

    if(reqIt == channel->requests.end())
    {
        PVA_LOG(LogLevel::DEBUG,"Request 0x%08X not found; "
               "already destroyed or never INIT'd\n",
               requestID);

        return true;
    }

    /*
     * Figure 3:
     *
     * destroy action
     *      |
     *      v
     * DESTROYED
     */
    reqIt->second =
        RequestState::DESTROYED;

    PVA_LOG(LogLevel::DEBUG,"Destroying request 0x%08X\n",
           requestID);

    /*
     * Remove the live request.
     */
    channel->requests.erase(reqIt);

    PVA_LOG(LogLevel::INFO,"===== DESTROY REQUEST COMPLETE =====\n");

    return true;
}

/**
 * @brief CANCEL_REQUEST.
 *
 * Cancelling a request that no longer exists is not an error: the client may
 * have raced a destroy.
 */
bool PVAConnection::handleCancelRequest(
    const uint8_t* payload,
    uint32_t payloadSize)
{
    PVA_LOG(LogLevel::INFO,
        "\n===== HANDLE CANCEL REQUEST =====\n");

    if(payload == nullptr)
        return false;

    if(payloadSize != 8)
    {
        PVA_LOG(LogLevel::DEBUG,
            "Invalid CANCEL_REQUEST payload size: %u\n",
            payloadSize);
        return false;
    }

    BufferReader reader(
        payload,
        payloadSize);
    reader.setByteOrder(endian);

    uint32_t serverChannelID;
    uint32_t requestID;

    if(!Serialization::readLE32(
           reader,
           serverChannelID))
        return false;

    if(!Serialization::read(reader, requestID, endian))
        return false;

    PVA_LOG(LogLevel::INFO,
        "Server Channel ID : 0x%08X\n",
        serverChannelID);

    PVA_LOG(LogLevel::INFO,
        "Request ID        : 0x%08X\n",
        requestID);

    /*
     * Locate the channel.
     */
    ChannelContext* channel =
        findChannel(serverChannelID);

    if(channel == nullptr)
    {
        PVA_LOG(LogLevel::DEBUG,
            "CANCEL_REQUEST: channel 0x%08X not found\n",
            serverChannelID);

        /*
         * Cancellation of an already destroyed/non-existent
         * request must not terminate the TCP connection.
         */
        return true;
    }

    /*
     * Locate the request.
     */
    std::unordered_map<uint32_t, RequestState>::iterator reqIt =
        channel->requests.find(requestID);

    if(reqIt == channel->requests.end())
    {
        PVA_LOG(LogLevel::INFO,
            "CANCEL_REQUEST: request 0x%08X not found "
            "(already completed or destroyed)\n",
            requestID);

        /*
         * This is harmless. Keep the connection alive.
         */
        return true;
    }

    PVA_LOG(LogLevel::INFO,
        "Cancelling request 0x%08X\n",
        requestID);

    /*
     * Do not erase the request here.
     *
     * A subsequent DESTROY_REQUEST may still arrive.
     */
    reqIt->second =
        RequestState::READY;

    PVA_LOG(LogLevel::INFO,
        "CANCEL_REQUEST complete; "
        "request 0x%08X is READY\n",
        requestID);

    return true;
}
/**
 * @brief GET INIT reply: the status and the type (introspection) of the fields
 *        the pvRequest selected.
 */
bool PVAConnection::sendGetInitResponse(
        uint32_t serverID,
        uint32_t requestID)
{
    pva::osal::LockGuard frameLock(*sendMutex_);

    PVA_LOG(LogLevel::DEBUG,"\n===== TX GET INIT RESPONSE =====\n");

    std::vector<uint8_t> payloadStorage(64 * 1024);
    uint8_t* payload = payloadStorage.data();

    BufferWriter out(
        payload,
        payloadStorage.size());

    /*
     * ---------------------------------------------------------
     * Request ID
     * ---------------------------------------------------------
     */
    pvawire::writeLE32(out, requestID);

    /*
     * ---------------------------------------------------------
     * GET INIT subcommand
     * ---------------------------------------------------------
     */
    out.put8(0x08);

    /*
     * ---------------------------------------------------------
     * Status = OK
     * ---------------------------------------------------------
     */
    out.put8(0xFF);

    /*
     * ---------------------------------------------------------
     * Find channel
     * ---------------------------------------------------------
     */
    ChannelContext* channel =
        findChannel(serverID);

    if(channel == nullptr)
    {
        PVA_LOG(LogLevel::DEBUG,
            "GET INIT: unknown server channel 0x%08X\n",
            serverID);

        return false;
    }

    /*
     * ---------------------------------------------------------
     * Access PV record under database lock.
     *
     * IMPORTANT:
     *
     * TypeDef is move-only because it owns its Field tree
     * using unique_ptr. Therefore we do NOT copy TypeDef.
     *
     * Instead, serialize the TypeDef while withRecord()
     * holds the database mutex.
     * ---------------------------------------------------------
     */


    bool found =
        database.withRecord(
            channel->channelName,
            [&](const PVRecord& record)
            {

                PVA_LOG(LogLevel::DEBUG,
                    "GET INIT PV        : %s\n",
                    channel->channelName.c_str());

                PVA_LOG(LogLevel::DEBUG,
                    "GET INIT data type : %d\n",
                    static_cast<int>(record.dataType));

                /*
                 * Serialize the TypeDef while the record
                 * is protected by the database mutex.
                 */
                if(!Serialization::writeFieldDesc(
                       out,
                       record.type.root()))
                {
                    PVA_LOG(LogLevel::DEBUG,
                        "GET INIT FieldDesc serialization FAILED\n");
                }
            });

    if(!found)
    {
        PVA_LOG(LogLevel::DEBUG,
            "GET INIT: PV not found: %s\n",
            channel->channelName.c_str());

        return false;
    }

    /*
     * ---------------------------------------------------------
     * Check serialization
     * ---------------------------------------------------------
     */
    if(!out.good())
    {
        PVA_LOG(LogLevel::DEBUG,
            "GET INIT payload serialization FAILED\n");

        return false;
    }

    uint32_t payloadSize =
        static_cast<uint32_t>(
            out.position());

    PVA_LOG(LogLevel::DEBUG,
        "GET INIT payload size = %u\n",
        payloadSize);

    PVA_LOG(LogLevel::DEBUG,
        "GET INIT request ID : 0x%08X\n",
        requestID);

    /*
     * ---------------------------------------------------------
     * PVA TCP header
     * ---------------------------------------------------------
     */
    uint8_t header[8];

    header[0] = 0xCA;
    header[1] = 0x02;
    header[2] = 0x40;
    header[3] = 0x0A;

    header[4] =
        static_cast<uint8_t>(
            payloadSize & 0xFF);

    header[5] =
        static_cast<uint8_t>(
            (payloadSize >> 8) & 0xFF);

    header[6] =
        static_cast<uint8_t>(
            (payloadSize >> 16) & 0xFF);

    header[7] =
        static_cast<uint8_t>(
            (payloadSize >> 24) & 0xFF);

    /*
     * ---------------------------------------------------------
     * Debug header
     * ---------------------------------------------------------
     */
    PVA_LOG(LogLevel::DEBUG,"GET INIT header:\n");

    for(size_t i = 0;
        i < sizeof(header);
        ++i)
    {
        PVA_LOG(LogLevel::DEBUG,
            "%02X ",
            header[i]);
    }

    PVA_LOG(LogLevel::DEBUG,"\n");

    /*
     * ---------------------------------------------------------
     * Debug payload
     * ---------------------------------------------------------
     */
    PVA_LOG(LogLevel::DEBUG,"GET INIT payload:\n");

    for(uint32_t i = 0;
        i < payloadSize;
        ++i)
    {
        PVA_LOG(LogLevel::DEBUG,
            "%02X ",
            payload[i]);

        if((i + 1) % 16 == 0)
            PVA_LOG(LogLevel::DEBUG,"\n");
    }

    if(payloadSize % 16 != 0)
        PVA_LOG(LogLevel::DEBUG,"\n");

    /*
     * ---------------------------------------------------------
     * Send header
     * ---------------------------------------------------------
     */
    if(!sendAll(
           header,
           sizeof(header)))
    {
        PVA_LOG(LogLevel::DEBUG,
            "Failed to send GET INIT header\n");

        return false;
    }

    /*
     * ---------------------------------------------------------
     * Send payload
     * ---------------------------------------------------------
     */
    if(!sendAll(
           payload,
           payloadSize))
    {
        PVA_LOG(LogLevel::DEBUG,
            "Failed to send GET INIT payload\n");

        return false;
    }

    PVA_LOG(LogLevel::DEBUG,
        "GET INIT response sent\n");

    PVA_LOG(LogLevel::DEBUG,
        "Total PVA message = %zu bytes\n",
        sizeof(header) + payloadSize);

    PVA_LOG(LogLevel::DEBUG,
        "==================================\n");

    return true;
}

/**
 * @brief GET reply: the changed-bits (here every selected field) and the
 *        values.
 */
bool PVAConnection::sendGetValueResponse(
    const TypeDef& type,
    const PVValue& genericValue,
    uint32_t requestID){
    pva::osal::LockGuard frameLock(*sendMutex_);


	 PVA_LOG(LogLevel::DEBUG,"\n===== TX GET VALUE RESPONSE =====\n");

	    /*
	     * ------------------------------------------------
	     * Build changed BitSet from TypeDef
	     * ------------------------------------------------
	     */

	    BitSet changed;

	    if(!Serialization::buildChangedBitSet(
	           type,
	           changed))
	    {
	        PVA_LOG(LogLevel::DEBUG,"Failed to build changed BitSet\n");
	        return false;
	    }

	    /*
	     * Debug generated BitSet
	     * ------------------------------------------------
	     */

	    PVA_LOG(LogLevel::DEBUG,"Generated changed BitSet:\n");

	    for(size_t bit = 0;
	        bit < changed.size();
	        ++bit)
	    {
	        if(changed.test(bit))
	            PVA_LOG(LogLevel::DEBUG,"  bit %zu\n", bit);
	    }

	    /*
	     * ------------------------------------------------
	     * Build complete GET response payload
	     * ------------------------------------------------
	     */

	    std::vector<uint8_t> payloadStorage(responseCapacity(genericValue));
    uint8_t* payload = payloadStorage.data();

	    BufferWriter out(
	        payload,
	        payloadStorage.size());

	    /*
	     * ------------------------------------------------
	     * Request ID
	     * ------------------------------------------------
	     */

	    pvawire::writeLE32(out, requestID);

	    /*
	     * ------------------------------------------------
	     * GET VALUE subcommand
	     *
	     * 00 = GET VALUE
	     * ------------------------------------------------
	     */

	    out.put8(0x00);

	    /*
	     * ------------------------------------------------
	     * Status = OK
	     *
	     * FF = OK
	     * ------------------------------------------------
	     */

	    out.put8(0xFF);

	    /*
	     * ------------------------------------------------
	     * Changed BitSet
	     * ------------------------------------------------
	     */

	    if(!Serialization::writeBitSet(
	           out,
	           changed))
	    {
	        PVA_LOG(LogLevel::DEBUG,"Failed to write changed BitSet\n");
	        return false;
	    }

	    /*
	     * ------------------------------------------------
	     * Serialize PV value
	     *
	     * Stage 2 currently uses the existing NTScalar
	     * serializer internally.
	     * ------------------------------------------------
	     */


	    if(!Serialization::writeGenericPVValue(
	           out,
	           type,
	           genericValue,
	           changed))
	    {
	        PVA_LOG(LogLevel::DEBUG,"Failed to serialize generic PV value\n");
	        return false;
	    }
	    /*
	     * ------------------------------------------------
	     * Check buffer
	     * ------------------------------------------------
	     */

	    if(!out.good())
	    {
	        PVA_LOG(LogLevel::DEBUG,"GET response payload buffer error\n");
	        return false;
	    }

	    /*
	     * ------------------------------------------------
	     * Actual payload size
	     * ------------------------------------------------
	     */

	    size_t payloadSize =
	        out.position();

	    PVA_LOG(LogLevel::DEBUG,"GET response payload size = %zu\n",
	           payloadSize);

	    /*
	     * ------------------------------------------------
	     * PVA TCP Header
	     * ------------------------------------------------
	     */

	    uint8_t header[8];

	    header[0] = 0xCA;
	    header[1] = 0x02;

	    /*
	     * Server -> Client
	     * Little endian
	     */
	    header[2] = 0x40;

	    /*
	     * CMD_GET
	     */
	    header[3] = 0x0A;

	    /*
	     * Payload size - little endian
	     */
	    header[4] =
	        static_cast<uint8_t>(
	            payloadSize & 0xFF);

	    header[5] =
	        static_cast<uint8_t>(
	            (payloadSize >> 8) & 0xFF);

	    header[6] =
	        static_cast<uint8_t>(
	            (payloadSize >> 16) & 0xFF);

	    header[7] =
	        static_cast<uint8_t>(
	            (payloadSize >> 24) & 0xFF);

	    /*
	     * ------------------------------------------------
	     * Debug header
	     * ------------------------------------------------
	     */

	    PVA_LOG(LogLevel::DEBUG,"TX GET Header:\n");

	    for(size_t i = 0;
	        i < sizeof(header);
	        ++i)
	    {
	        PVA_LOG(LogLevel::DEBUG,"%02X ", header[i]);
	    }

	    PVA_LOG(LogLevel::DEBUG,"\n");

	    /*
	     * ------------------------------------------------
	     * Send header
	     * ------------------------------------------------
	     */

	    if(!sendAll(
	           header,
	           sizeof(header)))
	    {
	        PVA_LOG(LogLevel::DEBUG,"Failed to send GET response header\n");
	        return false;
	    }

	    /*
	     * ------------------------------------------------
	     * Send payload
	     * ------------------------------------------------
	     */

	    if(payloadSize > 0)
	    {
	        if(!sendAll(
	               payload,
	               payloadSize))
	        {
	            PVA_LOG(LogLevel::DEBUG,"Failed to send GET response payload\n");
	            return false;
	        }
	    }

	    /*
	     * ------------------------------------------------
	     * Debug complete PVA message
	     * ------------------------------------------------
	     */

	    PVA_LOG(LogLevel::DEBUG,"TX GET VALUE RESPONSE:\n");

	    for(size_t i = 0;
	        i < sizeof(header);
	        ++i)
	    {
	        PVA_LOG(LogLevel::DEBUG,"%02X ", header[i]);
	    }

	    for(size_t i = 0;
	        i < payloadSize;
	        ++i)
	    {
	        PVA_LOG(LogLevel::DEBUG,"%02X ", payload[i]);
	    }

	    PVA_LOG(LogLevel::DEBUG,"\n");

	    PVA_LOG(LogLevel::DEBUG,"Total PVA message = %zu bytes\n",
	           sizeof(header) + payloadSize);

	    PVA_LOG(LogLevel::DEBUG,"==================================\n");

	    /*
	     * ------------------------------------------------
	     * Debug payload only
	     * ------------------------------------------------
	     */

	    PVA_LOG(LogLevel::DEBUG,"GET VALUE PAYLOAD (%zu bytes):\n",
	           payloadSize);

	    for(size_t i = 0;
	        i < payloadSize;
	        ++i)
	    {
	        PVA_LOG(LogLevel::DEBUG,"%02X ", payload[i]);

	        if((i + 1) % 16 == 0)
	            PVA_LOG(LogLevel::DEBUG,"\n");
	    }

	    if(payloadSize % 16 != 0)
	        PVA_LOG(LogLevel::DEBUG,"\n");

	    return true;


}
/**
 * @brief ECHO.
 *
 * An echo while our probe is pending marks the peer responsive. The peer's
 * answer to our probe (our tag mirrored) needs no reply; the peer's own probe
 * is answered with the same bytes. (Any message resets the count of unanswered
 * probes; after 3 the connection is closed.)
 */
bool PVAConnection::handleEcho(
    const uint8_t* payload,
    uint32_t payloadSize)
{
    PVA_LOG(LogLevel::DEBUG,"\n===== HANDLE ECHO =====\n");

    /* Anything from the peer shows it is alive (Figure 1:
     * UNRESPONSIVE --echo_response_received--> RESPONSIVE). */
    const bool answerToOurProbe =
        payload != nullptr &&
        payloadSize == sizeof(kServerEchoTag) &&
        std::memcmp(payload, kServerEchoTag, sizeof(kServerEchoTag)) == 0;

    if(echoPending)
    {
        connState = ConnectionState::RESPONSIVE;
        echoPending = false;
    }

    if(answerToOurProbe)
    {
        /* The peer mirrored our probe: no reply-to-the-reply, or we would
         * ping-pong forever. */
        PVA_LOG(LogLevel::DEBUG,"Echo reply received; connection RESPONSIVE again\n");
        return true;
    }

    /*
     * Otherwise this is the peer's own unsolicited liveness probe
     * of us. struct echoResponse { byte[] samePayloadAsInRequest; }
     * -- mirror the payload back exactly.
     */
    PVA_LOG(LogLevel::DEBUG,"Unsolicited Echo from peer (%u bytes); mirroring back\n",
           payloadSize);

    return sendEchoMessage(payload, payloadSize);
}

/** @brief An ECHO frame with the given payload (at most 4 KiB). */
bool PVAConnection::sendEchoMessage(
    const uint8_t* payload,
    uint32_t payloadSize)
{
    pva::osal::LockGuard frameLock(*sendMutex_);

    if(payloadSize > 4096)
        return false;

    uint8_t header[8];

    header[0] = 0xCA;
    header[1] = 0x02;
    header[2] = 0x40;    /* server-sent, little-endian, application */
    header[3] = CMD_ECHO;

    header[4] = static_cast<uint8_t>(payloadSize & 0xFF);
    header[5] = static_cast<uint8_t>((payloadSize >> 8) & 0xFF);
    header[6] = static_cast<uint8_t>((payloadSize >> 16) & 0xFF);
    header[7] = static_cast<uint8_t>((payloadSize >> 24) & 0xFF);

    if(!sendAll(header, sizeof(header)))
        return false;

    if(payloadSize == 0)
        return true;

    return sendAll(payload, payloadSize);
}

/**
 * @brief Send an ECHO request with the server's tag ("PRAS"); the client's
 *        reply shows it is still there.
 *
 * Sent when the connection has been quiet for a receive timeout.
 */
bool PVAConnection::sendEchoRequest()
{
    PVA_LOG(LogLevel::DEBUG,"TX Echo probe\n");

    return sendEchoMessage(kServerEchoTag, sizeof(kServerEchoTag));
}




/**
 * @brief PUT: after INIT, the client sends a changed-bits set and the values;
 *        they are written into the record, which is processed (record.value
 *        put, as EPICS dbPutField), and the outcome is sent back.
 */
bool PVAConnection::handlePut(const uint8_t* payload,
                              uint32_t payloadSize)
{
    PVA_LOG(LogLevel::INFO,
        "\n===== HANDLE PUT =====\n");

    if(payload == nullptr)
        return false;

    /*
     * Minimum:
     *
     *   4 bytes : server channel ID
     *   4 bytes : request ID
     *   1 byte  : PUT subcommand
     */
    if(payloadSize < 9)
    {
        PVA_LOG(LogLevel::DEBUG,
            "PUT payload too small: %u\n",
            payloadSize);

        return false;
    }

    BufferReader reader(
        payload,
        payloadSize);
    reader.setByteOrder(endian);

    uint32_t serverID;
    uint32_t requestID;
    uint8_t subtype;

    /*
     * ---------------------------------------------------------
     * Server channel ID
     * ---------------------------------------------------------
     */
    if(!Serialization::read(
           reader,
           serverID,
           endian))
    {
        return false;
    }

    /*
     * ---------------------------------------------------------
     * Request ID
     * ---------------------------------------------------------
     */
    if(!Serialization::read(reader, requestID, endian))
        return false;

    /*
     * ---------------------------------------------------------
     * PUT subcommand
     * ---------------------------------------------------------
     */
    if(!reader.readU8(subtype))
        return false;

    PVA_LOG(LogLevel::INFO,
        "Server Channel ID : 0x%08X\n",
        serverID);

    PVA_LOG(LogLevel::INFO,
        "Request ID        : 0x%08X\n",
        requestID);

    PVA_LOG(LogLevel::INFO,
        "PUT subtype       : 0x%02X\n",
        subtype);

    /*
     * ---------------------------------------------------------
     * Find channel
     * ---------------------------------------------------------
     */
    ChannelContext* channel =
        findChannel(serverID);

    if(channel == nullptr)
    {
        PVA_LOG(LogLevel::DEBUG,
            "PUT: unknown server channel: 0x%08X\n",
            serverID);

        return sendRequestError(CMD_PUT, requestID, subtype, "unknown channel");
    }

    /* A channel without a record (an RPC service) has no value to put. */
    if(!database.exists(channel->channelName))
        return sendRequestError(CMD_PUT, requestID, subtype,
                                channel->channelName + " has no value (an RPC service: use RPC)");
    {
        const std::string refused = accessRefusal(channel->channelName, true);
        if(!refused.empty())
            return sendRequestError(CMD_PUT, requestID, subtype, refused);
    }

    PVA_LOG(LogLevel::INFO,
        "Channel Name      : %s\n",
        channel->channelName.c_str());

    /*
     * ---------------------------------------------------------
     * PUT INIT
     *
     * subtype = 0x08
     * ---------------------------------------------------------
     */
    if(subtype == 0x08)
    {
        PVA_LOG(LogLevel::INFO,
            "PUT INIT\n");

        const TypeDef* typePtr = nullptr;

        bool found =
            database.withRecord(
                channel->channelName,
                [&](const PVRecord& record)
                {
                    typePtr = &record.type;
                });

        if(!found || typePtr == nullptr)
        {
            PVA_LOG(LogLevel::DEBUG,
                "PUT INIT: PV not found: %s\n",
                channel->channelName.c_str());

            return false;
        }

        /*
         * Register PUT request.
         */
        channel->requests[requestID] =
            RequestState::INIT;

        /*
         * Send PUT INIT response containing
         * pvPutStructure description.
         */
        if(!sendPutInitResponse(
               requestID,
               *typePtr))
        {
            PVA_LOG(LogLevel::DEBUG,
                "PUT INIT response failed\n");

            channel->requests.erase(requestID);

            return false;
        }

        /*
         * PUT request is now ready.
         */
        channel->requests[requestID] =
            RequestState::READY;

        PVA_LOG(LogLevel::INFO,
            "PUT INIT complete; "
            "request 0x%08X is READY\n",
            requestID);

        return true;
    }

    /*
     * ---------------------------------------------------------
     * GET-PUT
     *
     * subtype = 0x40
     *
     * Return the current PV data that may be written.
     * ---------------------------------------------------------
     */
    if(subtype == 0x40)
    {
        PVA_LOG(LogLevel::INFO,
            "GET-PUT\n");

        /*
         * Find request.
         */
        auto reqIt =
            channel->requests.find(requestID);

        if(reqIt == channel->requests.end())
        {
            PVA_LOG(LogLevel::DEBUG,
                "GET-PUT rejected: "
                "unknown requestID=0x%08X\n",
                requestID);

            return false;
        }

        if(reqIt->second != RequestState::READY)
        {
            PVA_LOG(LogLevel::DEBUG,
                "GET-PUT rejected: "
                "requestID=0x%08X not READY\n",
                requestID);

            return false;
        }

        reqIt->second =
            RequestState::REQUEST_IN_PROGRESS;

        /*
         * Copy current PV value while database
         * mutex is held.
         *
         * TypeDef remains immutable.
         */
        const TypeDef* typePtr = nullptr;
        PVValue valueCopy;

        bool found =
            database.withRecord(
                channel->channelName,
                [&](const PVRecord& record)
                {
                    typePtr = &record.type;
                    valueCopy = record.value;
                });

        if(!found || typePtr == nullptr)
        {
            PVA_LOG(LogLevel::DEBUG,
                "GET-PUT: PV not found: %s\n",
                channel->channelName.c_str());

            reqIt->second =
                RequestState::READY;

            return false;
        }

        /*
         * Send GET-PUT response.
         */
        if(!sendPutGetResponse(
               requestID,
               *typePtr,
               valueCopy))
        {
            PVA_LOG(LogLevel::DEBUG,
                "GET-PUT response failed\n");

            reqIt->second =
                RequestState::READY;

            return false;
        }

        reqIt->second =
            RequestState::READY;

        PVA_LOG(LogLevel::INFO,
            "GET-PUT complete; "
            "request 0x%08X is READY\n",
            requestID);

        return true;
    }

    /*
     * ---------------------------------------------------------
     * PUT VALUE
     *
     * subtype = 0x00
     *
     * Payload after the 9-byte PUT header:
     *
     *   toPutBitSet
     *   pvPutStructureData
     * ---------------------------------------------------------
     */
    if(subtype == 0x00)
    {
        PVA_LOG(LogLevel::INFO,
            "PUT VALUE\n");

        /*
         * -----------------------------------------------------
         * Find request.
         * -----------------------------------------------------
         */
        auto reqIt =
            channel->requests.find(requestID);

        if(reqIt == channel->requests.end())
        {
            PVA_LOG(LogLevel::DEBUG,
                "PUT VALUE rejected: "
                "unknown requestID=0x%08X\n",
                requestID);

            return false;
        }

        /*
         * PUT VALUE is valid only after PUT INIT.
         */
        if(reqIt->second != RequestState::READY)
        {
            PVA_LOG(LogLevel::DEBUG,
                "PUT VALUE rejected: "
                "requestID=0x%08X not READY\n",
                requestID);

            return false;
        }

        /*
         * Mark request busy.
         */
        reqIt->second =
            RequestState::REQUEST_IN_PROGRESS;

        /*
         * -----------------------------------------------------
         * We decode into a temporary PVValue first.
         *
         * No database value is modified during decoding.
         * -----------------------------------------------------
         */
        BitSet changed;
        PVValue updatedValue;

        /*
         * We need the current value because a PVA PUT
         * may contain only the fields indicated by the
         * BitSet.
         */
        const TypeDef* typePtr = nullptr;
        PVValue currentValue;

        bool found =
            database.withRecord(
                channel->channelName,
                [&](const PVRecord& record)
                {
                    typePtr = &record.type;
                    currentValue = record.value;
                });

        if(!found || typePtr == nullptr)
        {
            PVA_LOG(LogLevel::DEBUG,
                "PUT VALUE: PV not found: %s\n",
                channel->channelName.c_str());

            reqIt->second =
                RequestState::READY;

            return false;
        }

        /*
         * Start with the current value.
         */
        updatedValue =
            currentValue;

        /*
         * -----------------------------------------------------
         * Read toPutBitSet.
         * -----------------------------------------------------
         */
        if(!Serialization::readBitSet(
               reader,
               changed))
        {
            PVA_LOG(LogLevel::DEBUG,
                "PUT VALUE: failed to read BitSet\n");

            reqIt->second =
                RequestState::READY;

            return false;
        }

        PVA_LOG(LogLevel::DEBUG,
            "PUT VALUE BitSet size = %zu\n",
            changed.size());

        for(size_t bit = 0;
            bit < changed.size();
            ++bit)
        {
            if(changed.test(bit))
            {
                PVA_LOG(
                    LogLevel::DEBUG,
                    "  bit %zu\n",
                    bit);
            }
        }

        /*
         * -----------------------------------------------------
         * Decode changed PV fields.
         * -----------------------------------------------------
         */
        if(!Serialization::readGenericPVValue(
               reader,
               *typePtr,
               changed,
               updatedValue))
        {
            PVA_LOG(LogLevel::DEBUG,
                "PUT VALUE: PV data decode failed\n");

            reqIt->second =
                RequestState::READY;

            if(!sendPutResponse(
                   requestID,
                   false))
            {
                return false;
            }

            return true;
        }

        /*
         * There should be no bytes left after
         * the PV structure data.
         */
        if(reader.remaining() != 0)
        {
            PVA_LOG(LogLevel::DEBUG,
                "PUT VALUE: %zu trailing bytes\n",
                reader.remaining());

            reqIt->second =
                RequestState::READY;

            if(!sendPutResponse(
                   requestID,
                   false))
            {
                return false;
            }

            return true;
        }

        /*
         * -----------------------------------------------------
         * IOC PUT
         *
         * PVAConnection no longer modifies PVRecord directly.
         *
         * The decoded value is passed to PARASIOC through
         * the IProcessVariable interface.
         * -----------------------------------------------------
         */
        PVA_LOG(LogLevel::INFO,
            "PUT VALUE: calling IOC service for %s\n",
            channel->channelName.c_str());

        std::string putError;
        if(!pvService.put(
               channel->channelName,
               updatedValue,
               putError))
        {
            PVA_LOG(LogLevel::DEBUG,
                "PUT VALUE: IOC put failed for %s%s%s\n",
                channel->channelName.c_str(),
                putError.empty() ? "" : ": ",
                putError.c_str());

            reqIt->second =
                RequestState::READY;

            if(!sendPutResponse(
                   requestID,
                   false,
                   putError))
            {
                return false;
            }

            return true;
        }

        /*
         * -----------------------------------------------------
         * PUT successful.
         * -----------------------------------------------------
         */
        PVA_LOG(LogLevel::INFO,
            "PUT VALUE applied to PV: %s\n",
            channel->channelName.c_str());

        /*
         * -----------------------------------------------------
         * Notify monitors.
         *
         * Read the value back after PARASIOC::put() committed it
         * (record support may have adjusted it), and stamp the copy
         * with an update sequence number while the record is locked.
         * -----------------------------------------------------
         */
        const TypeDef* monitorType = nullptr;
        PVValue monitorValue;
        uint64_t monitorSequence = 0;

        const bool monitorFound =
            publishOwnPuts() &&
            database.withRecord(
                channel->channelName,
                [&](const PVRecord& record)
                {
                    monitorType = &record.type;
                    monitorValue = record.value;
                    monitorSequence = PVDatabase::nextUpdateSequence();
                });

        if(monitorFound && monitorType != nullptr)
        {
            /*
             * Publish what the PUT really changed, not only what the
             * client wrote: record processing also updates alarm,
             * timeStamp and possibly other fields. The client's bits
             * stay in, so a PUT of an unchanged value is still reported.
             */
            BitSet monitorChanged(changed);
            Serialization::buildDiffBitSet(
                *monitorType,
                currentValue,
                monitorValue,
                monitorChanged);

            publishMonitorUpdate(
                channel->channelName,
                *monitorType,
                monitorValue,
                monitorChanged,
                monitorSequence);
        }

        /*
         * Request can be used again.
         */
        reqIt->second =
            RequestState::READY;

        /*
         * -----------------------------------------------------
         * Send PUT response.
         * -----------------------------------------------------
         */
        if(!sendPutResponse(
               requestID,
               true))
        {
            PVA_LOG(LogLevel::DEBUG,
                "PUT response failed\n");

            return false;
        }

        PVA_LOG(LogLevel::INFO,
            "PUT VALUE complete; "
            "request 0x%08X is READY\n",
            requestID);

        return true;
    }

    /*
     * ---------------------------------------------------------
     * Unknown PUT subtype
     * ---------------------------------------------------------
     */
    PVA_LOG(LogLevel::DEBUG,
        "Unknown PUT subtype: 0x%02X\n",
        subtype);

    return false;
}


/** @brief PUT INIT reply: the status and the type the client may write. */
bool PVAConnection::sendPutInitResponse(
    uint32_t requestID,
    const TypeDef& type)
{
    pva::osal::LockGuard frameLock(*sendMutex_);

    PVA_LOG(LogLevel::INFO,
        "\n===== TX PUT INIT RESPONSE =====\n");

    std::vector<uint8_t> payloadStorage(64 * 1024);
    uint8_t* payload = payloadStorage.data();

    BufferWriter out(
        payload,
        payloadStorage.size());

    /*
     * Request ID
     */
    pvawire::writeLE32(out, requestID);

    /*
     * PUT INIT response subcommand
     */
    out.put8(0x08);

    /*
     * Status = OK
     */
    out.put8(0xFF);

    /*
     * pvPutStructure
     */
    if(!Serialization::writeFieldDesc(
           out,
           type.root()))
    {
        PVA_LOG(LogLevel::DEBUG,
            "PUT INIT FieldDesc serialization failed\n");

        return false;
    }

    if(!out.good())
    {
        PVA_LOG(LogLevel::DEBUG,
            "PUT INIT response buffer error\n");

        return false;
    }

    size_t payloadSize =
        out.position();

    /*
     * PVA TCP header
     */
    uint8_t header[8];

    header[0] = 0xCA;
    header[1] = 0x02;
    header[2] = 0x40;
    header[3] = CMD_PUT;

    header[4] =
        static_cast<uint8_t>(
            payloadSize & 0xFF);

    header[5] =
        static_cast<uint8_t>(
            (payloadSize >> 8) & 0xFF);

    header[6] =
        static_cast<uint8_t>(
            (payloadSize >> 16) & 0xFF);

    header[7] =
        static_cast<uint8_t>(
            (payloadSize >> 24) & 0xFF);

    PVA_LOG(LogLevel::DEBUG,
        "PUT INIT response payload size = %zu\n",
        payloadSize);

    if(!sendAll(
           header,
           sizeof(header)))
    {
        PVA_LOG(LogLevel::DEBUG,
            "Failed to send PUT INIT header\n");

        return false;
    }

    if(!sendAll(
           payload,
           payloadSize))
    {
        PVA_LOG(LogLevel::DEBUG,
            "Failed to send PUT INIT payload\n");

        return false;
    }

    PVA_LOG(LogLevel::INFO,
        "PUT INIT response sent\n");

    return true;
}
/**
 * @brief PUT reply: OK, or an error status with its message (e.g. a value out
 *        of range, or access denied).
 */
bool PVAConnection::sendPutResponse(
    uint32_t requestID,
    bool ok,
    const std::string& message)
{
    pva::osal::LockGuard frameLock(*sendMutex_);

    uint8_t payload[320];

    BufferWriter out(
        payload,
        sizeof(payload));

    /*
     * Request ID
     */
    pvawire::writeLE32(out, requestID);

    /*
     * PUT response subcommand
     */
    out.put8(0x00);

    /*
     * Status
     *
     * FF = OK
     */
    /* pvData Status: OK is the single byte 0xFF; any other status is the
     * type followed by a message and a call tree. */
    if(ok)
        out.put8(0xFF);
    else
        pvawire::writeStatus(out, pvawire::STATUS_ERROR,
                             message.empty() ? std::string("put rejected by record or device support")
                                             : message.substr(0, 256));

    size_t payloadSize =
        out.position();

    uint8_t header[8];

    header[0] = 0xCA;
    header[1] = 0x02;
    header[2] = 0x40;
    header[3] = CMD_PUT;

    header[4] =
        static_cast<uint8_t>(
            payloadSize & 0xFF);

    header[5] =
        static_cast<uint8_t>(
            (payloadSize >> 8) & 0xFF);

    header[6] =
        static_cast<uint8_t>(
            (payloadSize >> 16) & 0xFF);

    header[7] =
        static_cast<uint8_t>(
            (payloadSize >> 24) & 0xFF);

    if(!sendAll(
           header,
           sizeof(header)))
        return false;

    if(!sendAll(
           payload,
           payloadSize))
        return false;

    PVA_LOG(LogLevel::INFO,
        "PUT response sent (%s)\n",
        ok ? "OK" : "ERROR");

    return true;
}

/**
 * @brief PUT_GET reply: the record's values after the put and its processing.
 */
bool PVAConnection::sendPutGetResponse(
    uint32_t requestID,
    const TypeDef& type,
    const PVValue& value)
{
    pva::osal::LockGuard frameLock(*sendMutex_);

    PVA_LOG(LogLevel::INFO,
        "\n===== TX GET-PUT RESPONSE =====\n");

    /*
     * Build BitSet containing all writable
     * primitive fields.
     *
     * For the current implementation we expose
     * the complete structure.
     */
    BitSet returnedDataBitSet;

    if(!Serialization::buildChangedBitSet(
           type,
           returnedDataBitSet))
    {
        PVA_LOG(LogLevel::DEBUG,
            "Failed to build GET-PUT BitSet\n");

        return false;
    }

    std::vector<uint8_t> payloadStorage(responseCapacity(value));
    uint8_t* payload = payloadStorage.data();

    BufferWriter out(
        payload,
        payloadStorage.size());

    /*
     * Request ID
     */
    if(!pvawire::writeLE32(out, requestID))
        return false;

    /*
     * GET-PUT response subtype
     */
    out.put8(0x40);

    /*
     * Status = OK
     */
    out.put8(0xFF);

    /*
     * Returned data BitSet
     */
    if(!Serialization::writeBitSet(
           out,
           returnedDataBitSet))
    {
        PVA_LOG(LogLevel::DEBUG,
            "Failed to write GET-PUT BitSet\n");

        return false;
    }
    /*
     * Current PV data.
     */
    if(!Serialization::writeGenericPVValue(
           out,
           type,
           value,
           returnedDataBitSet))
    {
        PVA_LOG(LogLevel::DEBUG,
            "Failed to write GET-PUT PV value\n");

        return false;
    }

    if(!out.good())
    {
        PVA_LOG(LogLevel::DEBUG,
            "GET-PUT response buffer error\n");

        return false;
    }

    size_t payloadSize =
        out.position();

    /*
     * PVA TCP header
     */
    uint8_t header[8];

    header[0] = 0xCA;
    header[1] = 0x02;

    /*
     * Server -> Client
     * Little endian
     */
    header[2] = 0x40;

    /*
     * CMD_PUT
     */
    header[3] = CMD_PUT;

    /*
     * Payload size
     */
    header[4] =
        static_cast<uint8_t>(
            payloadSize & 0xFF);

    header[5] =
        static_cast<uint8_t>(
            (payloadSize >> 8) & 0xFF);

    header[6] =
        static_cast<uint8_t>(
            (payloadSize >> 16) & 0xFF);

    header[7] =
        static_cast<uint8_t>(
            (payloadSize >> 24) & 0xFF);

    PVA_LOG(LogLevel::DEBUG,
        "GET-PUT response payload size = %zu\n",
        payloadSize);

    /*
     * Send header.
     */
    if(!sendAll(
           header,
           sizeof(header)))
    {
        PVA_LOG(LogLevel::DEBUG,
            "Failed to send GET-PUT header\n");

        return false;
    }

    /*
     * Send payload.
     */
    if(payloadSize > 0)
    {
        if(!sendAll(
               payload,
               payloadSize))
        {
            PVA_LOG(LogLevel::DEBUG,
                "Failed to send GET-PUT payload\n");

            return false;
        }
    }

    PVA_LOG(LogLevel::INFO,
        "GET-PUT response sent\n");

    return true;
}

/**
 * @brief MONITOR: INIT selects fields and the queue size; START begins updates
 *        (the first complete, then only changes); STOP pauses them, DESTROY
 *        ends the subscription.
 */
bool PVAConnection::handleMonitor(
    const uint8_t* payload,
    uint32_t payloadSize)
{
    if(payloadSize < 9)
    {
        PVA_LOG(
            LogLevel::ERROR,
            "MONITOR payload too small: %u\n",
            payloadSize);

        return false;
    }

    BufferReader in(
        const_cast<uint8_t*>(payload),
        payloadSize);
    in.setByteOrder(endian);

    uint32_t serverChannelID = 0;
    uint32_t requestID = 0;
    uint8_t subcommand = 0;

    if(!Serialization::read(
           in,
           serverChannelID,
           endian))
    {
        return false;
    }

    if(!Serialization::read(
           in,
           requestID,
           endian))
    {
        return false;
    }

    if(!in.readU8(subcommand))
        return false;

    PVA_LOG(
        LogLevel::DEBUG,
        "MONITOR serverChannelID = 0x%08X\n",
        serverChannelID);

    PVA_LOG(
        LogLevel::DEBUG,
        "MONITOR requestID = 0x%08X\n",
        requestID);

    PVA_LOG(
        LogLevel::DEBUG,
        "MONITOR subcommand = 0x%02X\n",
        subcommand);

    switch(subcommand)
    {
        case 0x08:
        {
            /* A channel without a record (an RPC service) has nothing to monitor. */
            ChannelContext* target = findChannel(serverChannelID);
            if(target != nullptr && !database.exists(target->channelName))
                return sendRequestError(CMD_MONITOR, requestID, subcommand,
                                        target->channelName + " has no value (an RPC service: use RPC)");
            if(target != nullptr)
            {
                const std::string refused = accessRefusal(target->channelName, false);
                if(!refused.empty())
                    return sendRequestError(CMD_MONITOR, requestID, subcommand, refused);
            }
        }
            /*
             * MONITOR INIT
             *
             * The remaining bytes contain pvRequest.
             * We already accept the reference pvRequest used
             * by pvget:
             *
             * 80 00 01 05 "field" 80 00 00
             */
        	return handleMonitorInit(
        	    payload,
        	    payloadSize);

        case 0x44:
            /*
             * MONITOR START
             */
            return handleMonitorStart(
                serverChannelID,
                requestID);

        case 0x04:
            /*
             * MONITOR STOP
             */
            PVA_LOG(
                LogLevel::DEBUG,
                "MONITOR STOP request=0x%08X\n",
                requestID);

            {
                ChannelContext* channel = findChannel(serverChannelID);
                if(!channel)
                    return false;

                std::unordered_map<uint32_t, bool>::iterator monitor =
                    channel->monitors.find(requestID);
                if(monitor == channel->monitors.end())
                    return false;
                monitor->second = false;
                unregisterMonitor(this, channel->serverChannelID, requestID);
            }

            return true;

        case 0x10:
            /*
             * MONITOR DESTROY
             */
            PVA_LOG(
                LogLevel::DEBUG,
                "MONITOR DESTROY request=0x%08X\n",
                requestID);

            {
                ChannelContext* channel = findChannel(serverChannelID);
                if(!channel)
                    return false;

                channel->monitors.erase(requestID);
                channel->monitorQueueSizes.erase(requestID);
                unregisterMonitor(this, channel->serverChannelID, requestID);
            }

            return true;

        default:

            PVA_LOG(
                LogLevel::WARN,
                "MONITOR: unsupported subcommand 0x%02X\n",
                subcommand);

            return false;
    }
}

/**
 * @brief MONITOR INIT: parse the pvRequest (fields, queueSize), create the
 *        request and answer with the type.
 *
 * Updates only start with START.
 */
bool PVAConnection::handleMonitorInit(
    const uint8_t* payload,
    uint32_t payloadSize)
{
    if(payload == nullptr || payloadSize < 9)
        return false;

    BufferReader reader(
        payload,
        payloadSize);
    reader.setByteOrder(endian);

    uint32_t serverChannelID = 0;
    uint32_t requestID = 0;
    uint8_t subcommand = 0;

    /*
     * ---------------------------------------------------------
     * Read fixed monitor INIT header
     *
     *   int serverChannelID
     *   int requestID
     *   byte subcommand
     * ---------------------------------------------------------
     */
    if(!Serialization::read(
           reader,
           serverChannelID,
           endian))
        return false;

    if(!Serialization::read(
           reader,
           requestID,
           endian))
        return false;

    if(!reader.readU8(subcommand))
        return false;

    if(subcommand != 0x08)
    {
        PVA_LOG(
            LogLevel::ERROR,
            "MONITOR INIT: wrong subcommand 0x%02X\n",
            subcommand);

        return false;
    }

    /*
     * ---------------------------------------------------------
     * Locate channel
     * ---------------------------------------------------------
     */
    ChannelContext* channel =
        findChannel(serverChannelID);

    if(channel == nullptr)
    {
        PVA_LOG(
            LogLevel::ERROR,
            "MONITOR INIT: channel 0x%08X not found\n",
            serverChannelID);

        return sendRequestError(CMD_MONITOR, requestID, subcommand, "unknown channel");
    }

    if(channel->state != ChannelState::CONNECTED)
    {
        PVA_LOG(
            LogLevel::ERROR,
            "MONITOR INIT: channel is not connected\n");

        return false;
    }

    /*
     * ---------------------------------------------------------
     * The remaining bytes are the pvRequest interface/value.
     *
     * For the first softIoc-compatible implementation we accept
     * the standard pvRequest form used by the supplied capture:
     *
     *     field
     *
     * and consume the remaining request bytes.
     *
     * The request selection itself will be handled in the next
     * monitor step.
     * ---------------------------------------------------------
     */

    PVA_LOG(
        LogLevel::DEBUG,
        "MONITOR INIT: remaining pvRequest bytes = %zu\n",
        reader.remaining());

    /* The one pvRequest option PARAS uses for monitors: the queue size,
     * record[queueSize=N] (record._options.queueSize, text or integer).
     * A request that cannot be read is treated as field(): queue of 1. */
    size_t queueSize = 1;
    {
        PVValue pvRequest;
        if(reader.remaining() > 0 && pvawire::readFieldWithType(reader, introspection_, pvRequest))
        {
            const PVValue::Node* q = pvRequest.find("record._options.queueSize");
            if(q != nullptr)
            {
                long long n = 0;
                switch(q->kind)
                {
                case PVValue::Kind::String: n = std::atoll(q->stringValue.c_str()); break;
                case PVValue::Kind::Int32: n = q->int32Value; break;
                case PVValue::Kind::Int64: n = q->int64Value; break;
                case PVValue::Kind::Float64: n = static_cast<long long>(q->float64Value); break;
                default: break;
                }
                queueSize = MonitorOutbox::clampQueueSize(n);
            }
        }
    }

    /*
     * ---------------------------------------------------------
     * Get immutable TypeDef.
     * ---------------------------------------------------------
     */
    const TypeDef* typePtr = nullptr;

    bool found =
        database.withRecord(
            channel->channelName,
            [&](const PVRecord& record)
            {
                typePtr = &record.type;
            });

    if(!found || typePtr == nullptr)
    {
        PVA_LOG(
            LogLevel::ERROR,
            "MONITOR INIT: PV not found: %s\n",
            channel->channelName.c_str());

        return false;
    }

    /*
     * ---------------------------------------------------------
     * Request IDs are unique per connection.
     *
     * A monitor event on the wire carries only the request ID, so two
     * monitors sharing one ID (on the same or different channels) could
     * not be told apart by the client. Re-INIT of a live monitor would
     * also orphan its registration. Treat either as a protocol error.
     * ---------------------------------------------------------
     */
    if(requestIdInUse(requestID))
    {
        PVA_LOG(LogLevel::ERROR,
                "MONITOR INIT: request ID 0x%08X is already in use on this "
                "connection; closing connection\n",
                requestID);
        return false;
    }

    /*
     * ---------------------------------------------------------
     * Store monitor request.
     *
     * false = initialized, not STARTed yet.
     * ---------------------------------------------------------
     */
    channel->monitors[requestID] = false;
    channel->monitorQueueSizes[requestID] = queueSize;

    PVA_LOG(
        LogLevel::INFO,
        "MONITOR INIT accepted: PV=%s request=0x%08X queueSize=%zu\n",
        channel->channelName.c_str(),
        requestID,
        queueSize);

    /*
     * ---------------------------------------------------------
     * Send channelMonitorResponseInit
     * ---------------------------------------------------------
     */
    return sendMonitorInitResponse(
        *typePtr,
        requestID);
}

/**
 * @brief MONITOR INIT reply: the status and the type of the selected fields.
 */
bool PVAConnection::sendMonitorInitResponse(
    const TypeDef& type,
    uint32_t requestID)
{
    pva::osal::LockGuard frameLock(*sendMutex_);

    PVA_LOG(
        LogLevel::DEBUG,
        "\n===== TX MONITOR INIT RESPONSE =====\n");

    std::vector<uint8_t> payloadStorage(64 * 1024);
    uint8_t* payload = payloadStorage.data();

    BufferWriter out(
        payload,
        payloadStorage.size());

    /*
     * ---------------------------------------------------------
     * requestID
     * ---------------------------------------------------------
     */
    if(!Serialization::write(
           out,
           requestID,
           Endian::Little))
    {
        return false;
    }

    /*
     * ---------------------------------------------------------
     * MONITOR INIT subcommand
     * ---------------------------------------------------------
     *
     * 0x08 = INIT
     */
    if(!out.writeU8(0x08))
        return false;

    /*
     * ---------------------------------------------------------
     * Status = OK
     * ---------------------------------------------------------
     *
     * PVA status OK is encoded as 0xFF.
     */
    if(!out.writeU8(0xFF))
        return false;

    /*
     * ---------------------------------------------------------
     * pvStructureIF
     * ---------------------------------------------------------
     *
     * The existing TypeDef serializer generates the exact
     * introspection descriptor from the PV's actual TypeDef.
     */
    const TypeDef::Field* root =
        type.root();

    if(root == nullptr)
    {
        PVA_LOG(
            LogLevel::ERROR,
            "MONITOR INIT: TypeDef has no root\n");

        return false;
    }

    if(!Serialization::writeFieldDesc(
           out,
           root))
    {
        PVA_LOG(
            LogLevel::ERROR,
            "MONITOR INIT: failed to write FieldDesc\n");

        return false;
    }

    size_t payloadSize =
        out.position();

    /*
     * ---------------------------------------------------------
     * PVA message header
     * ---------------------------------------------------------
     */
    uint8_t header[8];

    header[0] = 0xCA;
    header[1] = 0x02;

    /*
     * 0x40 = server message
     */
    header[2] = 0x40;

    /*
     * 0x0D = MONITOR
     */
    header[3] = CMD_MONITOR;

    /*
     * Payload length.
     *
     * PVA TCP header length follows the negotiated byte order.
     * Current implementation is little-endian, matching the
     * supplied softIoc capture.
     */
    header[4] =
        static_cast<uint8_t>(
            payloadSize & 0xFF);

    header[5] =
        static_cast<uint8_t>(
            (payloadSize >> 8) & 0xFF);

    header[6] =
        static_cast<uint8_t>(
            (payloadSize >> 16) & 0xFF);

    header[7] =
        static_cast<uint8_t>(
            (payloadSize >> 24) & 0xFF);

    /*
     * ---------------------------------------------------------
     * Debug dump
     * ---------------------------------------------------------
     */
    PVA_LOG(
        LogLevel::DEBUG,
        "MONITOR INIT response header:\n");

    for(size_t i = 0; i < sizeof(header); ++i)
    {
        PVA_LOG(
            LogLevel::DEBUG,
            "%02X ",
            header[i]);
    }

    PVA_LOG(
        LogLevel::DEBUG,
        "\n");

    PVA_LOG(
        LogLevel::DEBUG,
        "MONITOR INIT response payload:\n");

    for(size_t i = 0; i < payloadSize; ++i)
    {
        PVA_LOG(
            LogLevel::DEBUG,
            "%02X ",
            payload[i]);

        if((i + 1) % 16 == 0)
            PVA_LOG(LogLevel::DEBUG, "\n");
    }

    if(payloadSize % 16 != 0)
        PVA_LOG(LogLevel::DEBUG, "\n");

    /*
     * ---------------------------------------------------------
     * Send complete message
     * ---------------------------------------------------------
     */
    if(!sendAll(
           header,
           sizeof(header)))
    {
        PVA_LOG(
            LogLevel::ERROR,
            "MONITOR INIT: failed to send header\n");

        return false;
    }

    if(!sendAll(
           payload,
           payloadSize))
    {
        PVA_LOG(
            LogLevel::ERROR,
            "MONITOR INIT: failed to send payload\n");

        return false;
    }

    PVA_LOG(
        LogLevel::INFO,
        "MONITOR INIT response sent: %zu bytes\n",
        sizeof(header) + payloadSize);

    return true;
}




/**
 * @brief Serialize one monitor update as a complete PVA frame.
 *
 * The send lock covers header and payload together so concurrent GET replies
 * and monitor events cannot interleave bytes on the same TCP stream.
 */
bool PVAConnection::sendMonitorEvent(
    const TypeDef& type,
    const PVValue& value,
	const BitSet& changed,
    uint32_t requestID,
    const BitSet& overrunBits)
{
    pva::osal::LockGuard frameLock(*sendMutex_);

    PVA_LOG(
        LogLevel::DEBUG,
        "\n===== TX MONITOR EVENT =====\n");

    /*
     * ---------------------------------------------------------
     * Build changed BitSet.
     *
     * For the initial monitor event we send the complete PV.
     * ---------------------------------------------------------
     */

    /*
     * ---------------------------------------------------------
     * Build monitor event payload
     *
     *   requestID
     *   subcommand = 0x00
     *   changedBitSet
     *   pvStructureData
     *   overrunBitSet
     * ---------------------------------------------------------
     */
    std::vector<uint8_t> payloadStorage(responseCapacity(value));
    uint8_t* payload = payloadStorage.data();

    BufferWriter out(
        payload,
        payloadStorage.size());

    /*
     * requestID
     */
    if(!Serialization::write(
           out,
           requestID,
           Endian::Little))
    {
        return false;
    }

    /*
     * Monitor event subcommand
     *
     * 0x00 = monitor data
     */
    if(!out.writeU8(0x00))
        return false;

    PVA_LOG(
        LogLevel::TRACE,
        "MONITOR EVENT BitSet size = %zu\n",
        changed.size());
    PVA_LOG(LogLevel::DEBUG,
            "MONITOR EVENT SET BITS:\n");

    for(size_t bit = 0; bit < changed.size(); ++bit)
    {
        if(changed.test(bit))
        {
            PVA_LOG(
                LogLevel::DEBUG,
                "  bit %zu\n",
                bit);
        }
    }

    /*
     * Changed BitSet
     */
    if(!Serialization::writeBitSet(
           out,
           changed))
    {
        PVA_LOG(
            LogLevel::ERROR,
            "MONITOR EVENT: failed to write changed BitSet\n");

        return false;
    }

    /*
     * PV structure data
     */
    if(!Serialization::writeGenericPVValue(
           out,
           type,
           value,
           changed))
    {
        PVA_LOG(
            LogLevel::ERROR,
            "MONITOR EVENT: failed to write PV value\n");

        return false;
    }

    /*
     * Overrun BitSet: fields whose earlier values were merged away because
     * the monitor's queue was full (empty for the initial event).
     */
    const BitSet& overrun = overrunBits;

    if(!Serialization::writeBitSet(
           out,
           overrun))
    {
        PVA_LOG(
            LogLevel::ERROR,
            "MONITOR EVENT: failed to write overrun BitSet\n");

        return false;
    }

    if(!out.good())
    {
        PVA_LOG(
            LogLevel::ERROR,
            "MONITOR EVENT: output buffer error\n");

        return false;
    }

    size_t payloadSize =
        out.position();

    /*
     * ---------------------------------------------------------
     * PVA TCP header
     * ---------------------------------------------------------
     */
    uint8_t header[8];

    header[0] = 0xCA;
    header[1] = 0x02;

    /*
     * Server -> Client
     */
    header[2] = 0x40;

    /*
     * CMD_MONITOR
     */
    header[3] = CMD_MONITOR;

    /*
     * Payload size - little endian.
     */
    header[4] =
        static_cast<uint8_t>(
            payloadSize & 0xFF);

    header[5] =
        static_cast<uint8_t>(
            (payloadSize >> 8) & 0xFF);

    header[6] =
        static_cast<uint8_t>(
            (payloadSize >> 16) & 0xFF);

    header[7] =
        static_cast<uint8_t>(
            (payloadSize >> 24) & 0xFF);

    /*
     * ---------------------------------------------------------
     * Debug
     * ---------------------------------------------------------
     */
    PVA_LOG(
        LogLevel::DEBUG,
        "MONITOR EVENT header:\n");

    for(size_t i = 0;
        i < sizeof(header);
        ++i)
    {
        PVA_LOG(
            LogLevel::DEBUG,
            "%02X ",
            header[i]);
    }

    PVA_LOG(
        LogLevel::DEBUG,
        "\n");

    PVA_LOG(
        LogLevel::DEBUG,
        "MONITOR EVENT payload (%zu bytes):\n",
        payloadSize);

    for(size_t i = 0;
        i < payloadSize;
        ++i)
    {
        PVA_LOG(
            LogLevel::DEBUG,
            "%02X ",
            payload[i]);

        if((i + 1) % 16 == 0)
            PVA_LOG(
                LogLevel::DEBUG,
                "\n");
    }

    if(payloadSize % 16 != 0)
        PVA_LOG(
            LogLevel::DEBUG,
            "\n");

    /*
     * ---------------------------------------------------------
     * Send header
     * ---------------------------------------------------------
     */
    if(!sendAll(
           header,
           sizeof(header)))
    {
        PVA_LOG(
            LogLevel::ERROR,
            "MONITOR EVENT: failed to send header\n");

        return false;
    }

    /*
     * ---------------------------------------------------------
     * Send payload
     * ---------------------------------------------------------
     */
    if(payloadSize > 0)
    {
        if(!sendAll(
               payload,
               payloadSize))
        {
            PVA_LOG(
                LogLevel::ERROR,
                "MONITOR EVENT: failed to send payload\n");

            return false;
        }
    }

    PVA_LOG(
        LogLevel::INFO,
        "MONITOR EVENT sent: request=0x%08X, %zu bytes\n",
        requestID,
        sizeof(header) + payloadSize);

    return true;
}


/**
 * @brief MONITOR START.
 *
 * Idempotent: a repeated START makes no second registration or initial event.
 * The subscriber is registered before the initial snapshot is taken, and older
 * updates are dropped by sequence number, so the client never sees a value
 * older than its first one.
 */
bool PVAConnection::handleMonitorStart(
    uint32_t serverChannelID,
    uint32_t requestID)
{
    PVA_LOG(LogLevel::DEBUG, "\n===== MONITOR START =====\n");

    ChannelContext* channel = findChannel(serverChannelID);
    if(channel == nullptr)
    {
        PVA_LOG(LogLevel::ERROR,
                "MONITOR START: channel not found serverChannelID=0x%08X\n",
                serverChannelID);
        return true;   // the channel is gone: nothing to start
    }

    /* MONITOR INIT must have created the request first. */
    std::unordered_map<uint32_t, bool>::iterator monitor =
        channel->monitors.find(requestID);
    if(monitor == channel->monitors.end())
    {
        PVA_LOG(LogLevel::ERROR,
                "MONITOR START: request 0x%08X was not initialized\n",
                requestID);
        return false;
    }

    /* START is idempotent: a retransmitted START must not create a second
     * registration or a second initial event. */
    if(monitor->second)
        return true;

    if(!startMonitorSender())
    {
        PVA_LOG(LogLevel::ERROR,
                "MONITOR START: cannot start monitor sender task\n");
        return false;
    }

    /* Register before taking the initial snapshot. Any update copied after
     * the snapshot then reaches this subscriber, and any update copied
     * before it carries an older sequence number and is discarded by the
     * outbox, so the client never sees a value older than its initial one. */
    {
        pva::osal::LockGuard lock(monitorRegistryMutex());
        MonitorRegistration registration;
        registration.owner = this;
        registration.outbox = monitorOutbox_;
        registration.channelName = channel->channelName;
        registration.key.serverChannelID = channel->serverChannelID;
        registration.key.requestID = requestID;
        /* The queue size takes effect before any update can be posted. */
        const std::unordered_map<uint32_t, size_t>::const_iterator q = channel->monitorQueueSizes.find(requestID);
        monitorOutbox_->setQueueSize(registration.key, q != channel->monitorQueueSizes.end() ? q->second : 1);
        monitorRegistry().push_back(registration);
    }
    monitor->second = true;

    PVA_LOG(LogLevel::INFO,
            "MONITOR START accepted: PV=%s request=0x%08X connection=%p\n",
            channel->channelName.c_str(), requestID,
            static_cast<void*>(this));

    /* Queue the initial event: the complete current value. MONITOR START has
     * no protocol response of its own; this event is the reply. */
    const TypeDef* type = nullptr;
    PVValue value;
    uint64_t sequence = 0;
    const bool found = database.withRecord(
        channel->channelName,
        [&](const PVRecord& record)
        {
            type = &record.type;
            value = record.value;
            sequence = PVDatabase::nextUpdateSequence();
        });

    BitSet changed;
    if(!found || type == nullptr ||
       !Serialization::buildChangedBitSet(*type, changed))
    {
        unregisterMonitor(this, channel->serverChannelID, requestID);
        monitor->second = false;
        PVA_LOG(LogLevel::ERROR,
                "MONITOR START: cannot build initial event for %s\n",
                channel->channelName.c_str());
        return false;
    }

    MonitorKey key;
    key.serverChannelID = channel->serverChannelID;
    key.requestID = requestID;
    monitorOutbox_->post(key, *type, value, changed, sequence);
    return true;
}


// ============================================================================
// GET_FIELD (pvinfo) and RPC (pvcall, pvlist <server>)
// ============================================================================

namespace
{
/**
 * @brief Largest GET_FIELD / RPC response; covers a channel list of several
 *        thousand names.
 */
const std::size_t MAX_RESPONSE = 256 * 1024;
}

namespace
{
/** @brief Upper bound of the encoded size of a value node (data only). */
std::size_t valueBytes(const PVValue::Node& node)
{
    std::size_t total = 16 + node.stringValue.size() + node.rawBytes.size() +
                        node.doubleArrayValue.size() * 8;
    for(std::size_t i = 0; i < node.stringArrayValue.size(); ++i)
        total += 5 + node.stringArrayValue[i].size();
    for(std::map<std::string, PVValue::Node>::const_iterator it = node.children.begin();
        it != node.children.end(); ++it)
        total += valueBytes(it->second);
    for(std::size_t i = 0; i < node.structureArrayValue.size(); ++i)
        total += 1 + valueBytes(node.structureArrayValue[i]);
    return total;
}
}

std::size_t PVAConnection::responseCapacity(const PVValue& value)
{
    /* Value data plus room for headers, change sets and introspection. */
    return valueBytes(value.root) + 64 * 1024;
}

uint32_t PVAConnection::messageSize(const uint8_t* header)
{
    if(header[2] & 0x80)
        return (static_cast<uint32_t>(header[4]) << 24) | (static_cast<uint32_t>(header[5]) << 16) |
               (static_cast<uint32_t>(header[6]) << 8) | static_cast<uint32_t>(header[7]);
    return static_cast<uint32_t>(header[4]) | (static_cast<uint32_t>(header[5]) << 8) |
           (static_cast<uint32_t>(header[6]) << 16) | (static_cast<uint32_t>(header[7]) << 24);
}

std::size_t PVAConnection::recordCapacity(const std::string& name, std::size_t incomingBytes)
{
    std::size_t capacity = MAX_RESPONSE;
    database.withRecord(name, [&](const PVRecord& record)
    {
        capacity = std::max(capacity, responseCapacity(record.value));
    });
    /* A write may make the value larger than it is now. */
    return std::max(capacity, incomingBytes + 64 * 1024);
}

bool PVAConnection::sendRequestError(uint8_t command, uint32_t requestID, uint8_t subcommand,
                                     const std::string& error)
{
    PVA_LOG(LogLevel::INFO, "request 0x%08X refused: %s\n", requestID, error.c_str());
    std::vector<uint8_t> buffer(64 + error.size());
    BufferWriter out(buffer.data(), buffer.size());
    pvawire::writeLE32(out, requestID);
    out.writeU8(subcommand);
    pvawire::writeStatus(out, pvawire::STATUS_ERROR, error);
    return sendFrame(command, buffer.data(), out.position());
}

/**
 * @brief One server application message: header (0xCA, version 2, flags 0x40 =
 *        from server, little-endian, the command, the size) and the payload.
 */
bool PVAConnection::sendFrame(uint8_t command, const uint8_t* payload, std::size_t size)
{
    std::vector<uint8_t> frame(8 + size);
    frame[0] = 0xCA;
    frame[1] = 0x02;
    frame[2] = 0x40;  // application message from server, little-endian
    frame[3] = command;
    for(int i = 0; i < 4; ++i)
        frame[4 + i] = static_cast<uint8_t>(size >> (8 * i));
    if(size != 0)
        std::memcpy(&frame[8], payload, size);

    /* One sendAll() call under the send mutex keeps the frame contiguous. */
    pva::osal::LockGuard frameLock(*sendMutex_);
    return sendAll(frame.data(), frame.size());
}

/** @brief GET_FIELD (pvinfo): the type of the channel, or of one sub-field. */
bool PVAConnection::handleGetField(const uint8_t* payload, uint32_t payloadSize)
{
    BufferReader in(payload, payloadSize);
    in.setByteOrder(endian);
    uint32_t serverChannelID = 0, requestID = 0;
    if(!pvawire::readLE32(in, serverChannelID) || !pvawire::readLE32(in, requestID))
        return false;  // malformed frame
    std::string subField;
    pvawire::readString(in, subField);  // optional; empty means the whole type

    std::vector<uint8_t> buffer(MAX_RESPONSE);
    BufferWriter out(buffer.data(), buffer.size());
    pvawire::writeLE32(out, requestID);

    ChannelContext* channel = findChannel(serverChannelID);
    std::string error;
    if(channel == nullptr)
        error = "unknown channel";
    else if(!database.exists(channel->channelName))
        error = "channel " + channel->channelName + " is an RPC service and has no data type";
    else
    {
        bool fieldFound = false;
        database.withRecord(channel->channelName, [&](const PVRecord& record)
        {
            const TypeDef::Field* field = subField.empty() ? record.type.root()
                                                           : record.type.find(subField);
            if(field == nullptr)
                return;
            fieldFound = true;
            pvawire::writeStatus(out, pvawire::STATUS_OK);
            pvawire::writeFieldDesc(out, *field);
        });
        if(!fieldFound)
            error = "no field '" + subField + "' in " + channel->channelName;
    }

    if(!error.empty())
    {
        PVA_LOG(LogLevel::INFO, "GET_FIELD request 0x%08X: %s\n", requestID, error.c_str());
        BufferWriter errorOut(buffer.data(), buffer.size());
        pvawire::writeLE32(errorOut, requestID);
        pvawire::writeStatus(errorOut, pvawire::STATUS_ERROR, error);
        return sendFrame(CMD_GET_FIELD, buffer.data(), errorOut.position());
    }
    if(!out.good())
        return false;
    return sendFrame(CMD_GET_FIELD, buffer.data(), out.position());
}

/**
 * @brief The server's own RPC service (pvlist, pvinfo on the server): op
 *        "channels" lists the PV names, "info" gives version and product.
 */
bool PVAConnection::serverInformation(const PVValue& arguments, TypeDef& type,
                                      PVValue& result, std::string& error)
{
    std::string op;
    if(!rpcArgument(arguments, "op", op))
        op = "channels";

    if(op == "channels")
    {
        std::vector<std::string> names = database.names();
        const std::vector<std::string> services = RpcServiceRegistry::names();
        names.insert(names.end(), services.begin(), services.end());
        std::sort(names.begin(), names.end());
        rpcResultStringArray(names, type, result);
        return true;
    }
    if(op == "info")
    {
        type = TypeDef(Struct, "");
        type.addField(type.root(), String, "version");
        type.addField(type.root(), String, "implLang");
        type.addField(type.root(), String, "product");
        type.assignOffsets();
        result = PVValue();
        result.setString("version", "PARAS V17");
        result.setString("implLang", "cpp");
        result.setString("product", "PARAS - Particle Accelerator Realtime Automation System");
        return true;
    }
    error = "unsupported server operation '" + op + "' (supported: channels, info)";
    return false;
}

/**
 * @brief RPC: arguments go to the registered service for this channel name
 *        (PVARpc.h); its result structure is sent back.
 */
bool PVAConnection::handleRpc(const uint8_t* payload, uint32_t payloadSize)
{
    BufferReader in(payload, payloadSize);
    in.setByteOrder(endian);
    uint32_t serverChannelID = 0, requestID = 0;
    uint8_t subcommand = 0;
    if(!pvawire::readLE32(in, serverChannelID) || !pvawire::readLE32(in, requestID) ||
       !in.readU8(subcommand))
        return false;  // malformed frame

    ChannelContext* channel = findChannel(serverChannelID);
    const bool isServerChannel = channel != nullptr && channel->channelName == PVA_SERVER_CHANNEL;
    IRpcService* service = channel != nullptr ? RpcServiceRegistry::find(channel->channelName) : 0;

    std::vector<uint8_t> buffer(MAX_RESPONSE);
    BufferWriter out(buffer.data(), buffer.size());
    pvawire::writeLE32(out, requestID);
    out.writeU8(subcommand);

    // ---- INIT -------------------------------------------------------------
    if(subcommand & 0x08)
    {
        std::string error;
        if(channel == nullptr)
            error = "unknown channel";
        else if(!isServerChannel && service == 0)
            error = "channel " + channel->channelName + " does not support RPC";
        else if(requestIdInUse(requestID))
            error = "request ID already in use";

        if(error.empty())
        {
            channel->requests[requestID] = RequestState::READY;
            pvawire::writeStatus(out, pvawire::STATUS_OK);
        }
        else
        {
            PVA_LOG(LogLevel::INFO, "RPC INIT 0x%08X: %s\n", requestID, error.c_str());
            pvawire::writeStatus(out, pvawire::STATUS_ERROR, error);
        }
        // The pvRequest that follows carries no options PARAS uses.
        return sendFrame(CMD_RPC, buffer.data(), out.position());
    }

    // ---- Request -------------------------------------------------------------
    std::string error;
    TypeDef resultType;
    PVValue result;
    PVValue arguments;

    std::unordered_map<uint32_t, RequestState>::iterator request;
    if(channel == nullptr)
        error = "unknown channel";
    else if(!isServerChannel && service == 0)
        /* The request table is shared by all request kinds: a GET's request
         * ID is READY too, so the service must be checked here as at INIT
         * (it was called through a null pointer before 2.18.1). */
        error = "channel " + channel->channelName + " does not support RPC";
    else if((request = channel->requests.find(requestID)) == channel->requests.end() ||
            request->second != RequestState::READY)
        error = "RPC request not initialized";
    else if(!pvawire::readFieldWithType(in, introspection_, arguments))
        error = "malformed RPC arguments";
    else
    {
        request->second = RequestState::REQUEST_IN_PROGRESS;
        const bool ok = isServerChannel ? serverInformation(arguments, resultType, result, error)
                                        : service->call(arguments, resultType, result, error);
        request->second = RequestState::READY;
        if(!ok && error.empty())
            error = "RPC service failed";
    }

    if(error.empty())
    {
        pvawire::writeStatus(out, pvawire::STATUS_OK);
        if(!pvawire::writeFieldWithType(out, resultType, result) || !out.good())
            return false;
    }
    else
    {
        PVA_LOG(LogLevel::INFO, "RPC 0x%08X: %s\n", requestID, error.c_str());
        BufferWriter errorOut(buffer.data(), buffer.size());
        pvawire::writeLE32(errorOut, requestID);
        errorOut.writeU8(subcommand);
        pvawire::writeStatus(errorOut, pvawire::STATUS_ERROR, error);
        out = errorOut;
    }

    if(channel != nullptr && (subcommand & 0x10))
        channel->requests.erase(requestID);  // request carried the DESTROY flag

    return sendFrame(CMD_RPC, buffer.data(), out.position());
}

// ============================================================================
// PUT_GET (0x0C) and ARRAY (0x0E)
// ============================================================================

void PVAConnection::publishRecord(const std::string& name,
                                  const BitSet* changed,
                                  const PVValue* before)
{
    if(!publishOwnPuts())
        return;   // the IOC reports the put (see setPublishOwnPuts())
    const TypeDef* type = nullptr;
    PVValue value;
    uint64_t sequence = 0;
    if(!database.withRecord(name, [&](const PVRecord& record)
       {
           type = &record.type;
           value = record.value;
           sequence = PVDatabase::nextUpdateSequence();
       }) || type == nullptr)
        return;

    if(changed == nullptr)
    {
        publishMonitorUpdate(name, *type, value, sequence);
        return;
    }

    /* Add every field record processing changed (alarm, timeStamp, ...)
     * to the fields the client wrote. */
    BitSet all(*changed);
    if(before != nullptr)
        Serialization::buildDiffBitSet(*type, *before, value, all);
    publishMonitorUpdate(name, *type, value, all, sequence);
}

bool PVAConnection::writeFullValue(BufferWriter& out, const std::string& name)
{
    bool ok = false;
    database.withRecord(name, [&](const PVRecord& record)
    {
        BitSet all;
        ok = Serialization::buildChangedBitSet(record.type, all) &&
             Serialization::writeBitSet(out, all) &&
             Serialization::writeGenericPVValue(out, record.type, record.value, all);
    });
    return ok && out.good();
}

/**
 * @brief PUT_GET: write a value and read the result in one request.
 *   0x08 INIT     -> status, put type, get type (both the record type)
 *   0x00 PUT_GET  -> changed set + data in; status + full value out
 *   0x40 GET_GET  -> status + current value ("get" side)
 *   0x80 GET_PUT  -> status + current value ("put" side)
 *   0x10 flag     -> destroy the request after this operation
 */
bool PVAConnection::handlePutGet(const uint8_t* payload, uint32_t payloadSize)
{
    BufferReader in(payload, payloadSize);
    in.setByteOrder(endian);
    uint32_t serverChannelID = 0, requestID = 0;
    uint8_t subcommand = 0;
    if(!Serialization::read(in, serverChannelID, endian) ||
       !Serialization::read(in, requestID, endian) || !in.readU8(subcommand))
        return false;  // malformed frame

    ChannelContext* channel = findChannel(serverChannelID);
    std::vector<uint8_t> buffer(recordCapacity(channel != nullptr ? channel->channelName : std::string(), payloadSize));
    BufferWriter out(buffer.data(), buffer.size());
    pvawire::writeLE32(out, requestID);
    out.writeU8(subcommand);

    std::string error;
    const std::string name = channel != nullptr ? channel->channelName : std::string();

    if(subcommand & 0x08)
    {
        if(channel == nullptr)
            error = "unknown channel";
        else if(!database.exists(name))
            error = "channel " + name + " has no record value";
        else if(!accessRefusal(name, true).empty())
            error = accessRefusal(name, true);
        else if(requestIdInUse(requestID))
            error = "request ID already in use";

        if(error.empty())
        {
            bool typed = false;
            database.withRecord(name, [&](const PVRecord& record)
            {
                typed = pvawire::writeStatus(out, pvawire::STATUS_OK) &&
                        Serialization::writeFieldDesc(out, record.type.root()) &&   // put type
                        Serialization::writeFieldDesc(out, record.type.root());     // get type
            });
            if(!typed)
                return false;
            channel->requests[requestID] = RequestState::READY;
        }
    }
    else
    {
        std::unordered_map<uint32_t, RequestState>::iterator request;
        if(channel == nullptr)
            error = "unknown channel";
        else if((request = channel->requests.find(requestID)) == channel->requests.end() ||
                request->second != RequestState::READY)
            error = "PUT_GET request not initialized";
        else if((subcommand & 0xC0) == 0)
        {
            // PUT_GET: decode the changed fields against the record type.
            const TypeDef* type = nullptr;
            PVValue before;   // baseline for the monitor changed set
            database.withRecord(name, [&](const PVRecord& record)
            {
                type = &record.type;
                before = record.value;
            });
            BitSet changed;
            PVValue value;
            if(type == nullptr || !Serialization::readBitSet(in, changed) ||
               !Serialization::readGenericPVValue(in, *type, changed, value))
                error = "malformed PUT_GET data";
            else
            {
                request->second = RequestState::REQUEST_IN_PROGRESS;
                const bool written = pvService.put(name, value);
                request->second = RequestState::READY;
                if(!written)
                    error = "put rejected by " + name;
                else
                    publishRecord(name, &changed, &before);
            }
        }
        if(error.empty())
        {
            if(!pvawire::writeStatus(out, pvawire::STATUS_OK) || !writeFullValue(out, name))
                return false;
        }
    }

    if(!error.empty())
    {
        PVA_LOG(LogLevel::INFO, "PUT_GET 0x%08X: %s\n", requestID, error.c_str());
        out = BufferWriter(buffer.data(), buffer.size());
        pvawire::writeLE32(out, requestID);
        out.writeU8(subcommand);
        pvawire::writeStatus(out, pvawire::STATUS_ERROR, error);
    }
    if(channel != nullptr && (subcommand & 0x10))
        channel->requests.erase(requestID);
    return sendFrame(CMD_PUT_GET, buffer.data(), out.position());
}

namespace
{
/** @brief First field named in a pvRequest, e.g. "value" from field(value). */
std::string requestedField(const PVValue& pvRequest)
{
    const PVValue::Node* field = pvRequest.find("field");
    if(field != nullptr && !field->children.empty())
        return field->children.begin()->first;
    return "value";
}

/**
 * @brief The longest array an ARRAY request may make: what one message can
 *        carry.
 *
 * Checked before the array is resized, so that a request cannot make the server
 * allocate gigabytes (the record then applies its own NELM).
 */
const std::size_t kMaxArrayElements = PVA_MAX_MESSAGE_BYTES / 8;

/**
 * @brief A pvData size that must not be negative (ARRAY offsets, counts and
 *        lengths).
 *
 * @return false when the data ended or the size is -1
 */
bool readCount(BufferReader& in, std::size_t& value)
{
    int64_t size = 0;
    if(!pvawire::readSize(in, size) || size < 0)
        return false;
    value = static_cast<std::size_t>(size);
    return true;
}
}

/**
 * @brief ARRAY: partial access to an array field (waveform value).
 *   0x08 INIT        pvRequest selects the field -> status, array type
 *   0x40 GET         offset, count, stride -> status, elements
 *   0x00 PUT         offset, stride, elements -> status
 *   0x80 SET_LENGTH  length -> status
 *   0x04 GET_LENGTH  -> status, length
 *   0x10 flag        destroy the request after this operation
 * count 0 means "to the end"; stride must be at least 1.
 */
bool PVAConnection::handleArray(const uint8_t* payload, uint32_t payloadSize)
{
    BufferReader in(payload, payloadSize);
    in.setByteOrder(endian);
    uint32_t serverChannelID = 0, requestID = 0;
    uint8_t subcommand = 0;
    if(!Serialization::read(in, serverChannelID, endian) ||
       !Serialization::read(in, requestID, endian) || !in.readU8(subcommand))
        return false;  // malformed frame

    ChannelContext* channel = findChannel(serverChannelID);
    const std::string name = channel != nullptr ? channel->channelName : std::string();
    std::vector<uint8_t> buffer(recordCapacity(channel != nullptr ? channel->channelName : std::string(), payloadSize));
    BufferWriter out(buffer.data(), buffer.size());
    pvawire::writeLE32(out, requestID);
    out.writeU8(subcommand);
    std::string error;

    if(subcommand & 0x08)
    {
        PVValue pvRequest;
        std::string field = "value";
        if(pvawire::readFieldWithType(in, introspection_, pvRequest))
            field = requestedField(pvRequest);

        if(channel == nullptr)
            error = "unknown channel";
        else if(!database.exists(name))
            error = "channel " + name + " has no record value";
        else if(!accessRefusal(name, false).empty())
            error = accessRefusal(name, false);
        else if(requestIdInUse(requestID))
            error = "request ID already in use";
        else
        {
            bool isArray = false;
            database.withRecord(name, [&](const PVRecord& record)
            {
                const TypeDef::Field* f = record.type.find(field);
                isArray = f != nullptr && (f->type == PVATypeCode::DoubleArray ||
                                           f->type == PVATypeCode::StringArray);
                if(isArray)
                    isArray = pvawire::writeStatus(out, pvawire::STATUS_OK) &&
                              pvawire::writeFieldDesc(out, *f);
            });
            if(!isArray)
                error = "field '" + field + "' of " + name + " is not an array";
        }
        if(error.empty())
        {
            channel->requests[requestID] = RequestState::READY;
            arrayFields_[requestID] = field;
        }
    }
    else
    {
        std::unordered_map<uint32_t, RequestState>::iterator request;
        std::map<uint32_t, std::string>::const_iterator field = arrayFields_.find(requestID);
        if(channel == nullptr)
            error = "unknown channel";
        else if((request = channel->requests.find(requestID)) == channel->requests.end() ||
                field == arrayFields_.end())
            error = "ARRAY request not initialized";
        else if(!(subcommand & 0x40) && !(subcommand & 0x04) && !accessRefusal(name, true).empty())
            error = accessRefusal(name, true);                // PUT and SET_LENGTH write
        else
        {
            // Current array value.
            bool isString = false;
            std::vector<double> numbers;
            std::vector<std::string> strings;
            database.withRecord(name, [&](const PVRecord& record)
            {
                const TypeDef::Field* f = record.type.find(field->second);
                isString = f != nullptr && f->type == PVATypeCode::StringArray;
                const PVValue::Node* node = record.value.find(field->second);
                if(node != nullptr)
                {
                    numbers = node->doubleArrayValue;
                    strings = node->stringArrayValue;
                }
            });
            const std::size_t length = isString ? strings.size() : numbers.size();

            if(subcommand & 0x40)                       // GET
            {
                std::size_t offset = 0, count = 0, stride = 1;
                if(!readCount(in, offset) || !readCount(in, count) || !readCount(in, stride) || stride == 0)
                    error = "malformed ARRAY GET";
                else
                {
                    if(offset > length)
                        offset = length;
                    const std::size_t available = (length - offset + stride - 1) / stride;
                    if(count == 0 || count > available)
                        count = available;
                    pvawire::writeStatus(out, pvawire::STATUS_OK);
                    pvawire::writeSize(out, static_cast<uint32_t>(count));
                    for(std::size_t i = 0; i < count; ++i)
                    {
                        const std::size_t index = offset + i * stride;
                        if(isString)
                            pvawire::writeString(out, strings[index]);
                        else
                        {
                            uint64_t raw;
                            std::memcpy(&raw, &numbers[index], 8);
                            pvawire::writeLE64(out, raw);
                        }
                    }
                }
            }
            else if(subcommand & 0x04)                  // GET_LENGTH
            {
                pvawire::writeStatus(out, pvawire::STATUS_OK);
                pvawire::writeSize(out, static_cast<uint32_t>(length));
            }
            else
            {
                PVValue update;
                if(subcommand & 0x80)                   // SET_LENGTH
                {
                    std::size_t newLength = 0;
                    if(!readCount(in, newLength))
                        error = "malformed ARRAY SET_LENGTH";
                    else if(newLength > kMaxArrayElements)
                        error = "ARRAY SET_LENGTH too long";
                    else if(isString)
                    {
                        strings.resize(newLength);
                        update.setStringArray(field->second, strings);
                    }
                    else
                    {
                        numbers.resize(newLength, 0.0);
                        update.setDoubleArray(field->second, numbers);
                    }
                }
                else                                    // PUT
                {
                    std::size_t offset = 0, stride = 1, count = 0;
                    if(!readCount(in, offset) || !readCount(in, stride) || stride == 0 ||
                       !readCount(in, count))
                        error = "malformed ARRAY PUT";
                    else if(count > 0 && (offset >= kMaxArrayElements ||
                                          (count - 1) > (kMaxArrayElements - 1 - offset) / stride))
                        error = "ARRAY PUT beyond the longest array";
                    else
                    {
                        const std::size_t last = count == 0 ? 0 : offset + (count - 1) * stride + 1;
                        for(std::size_t i = 0; i < count && error.empty(); ++i)
                        {
                            const std::size_t index = offset + i * stride;
                            if(isString)
                            {
                                std::string v;
                                if(!pvawire::readString(in, v)) { error = "malformed ARRAY data"; break; }
                                if(strings.size() < last) strings.resize(last);
                                strings[index] = v;
                            }
                            else
                            {
                                uint64_t raw = 0;
                                double v = 0.0;
                                if(!pvawire::readLE64(in, raw)) { error = "malformed ARRAY data"; break; }
                                std::memcpy(&v, &raw, 8);
                                if(numbers.size() < last) numbers.resize(last, 0.0);
                                numbers[index] = v;
                            }
                        }
                        if(error.empty())
                        {
                            if(isString) update.setStringArray(field->second, strings);
                            else update.setDoubleArray(field->second, numbers);
                        }
                    }
                }

                if(error.empty())
                {
                    request->second = RequestState::REQUEST_IN_PROGRESS;
                    const bool written = pvService.put(name, update);
                    request->second = RequestState::READY;
                    if(!written)
                        error = "array update rejected by " + name;
                    else
                    {
                        publishRecord(name, nullptr);
                        pvawire::writeStatus(out, pvawire::STATUS_OK);
                    }
                }
            }
        }
    }

    if(!error.empty())
    {
        PVA_LOG(LogLevel::INFO, "ARRAY 0x%08X: %s\n", requestID, error.c_str());
        out = BufferWriter(buffer.data(), buffer.size());
        pvawire::writeLE32(out, requestID);
        out.writeU8(subcommand);
        pvawire::writeStatus(out, pvawire::STATUS_ERROR, error);
    }
    if(channel != nullptr && (subcommand & 0x10))
    {
        channel->requests.erase(requestID);
        arrayFields_.erase(requestID);
    }
    return out.good() && sendFrame(CMD_ARRAY, buffer.data(), out.position());
}

void PVAConnection::setSearchIdentity(const uint8_t guid[12], uint16_t tcpPort)
{
    std::memcpy(searchGuid_, guid, sizeof(searchGuid_));
    searchTcpPort_ = tcpPort;
}

/**
 * @brief A search received over TCP (clients may search on an open connection):
 *        answered like a UDP search.
 */
bool PVAConnection::handleSearch(const uint8_t* header,
                                 const uint8_t* payload,
                                 uint32_t payloadSize)
{
    /* PVASearchRequest parses a whole message, header included. */
    std::vector<uint8_t> packet(header, header + 8);
    if(payloadSize > 0)
        packet.insert(packet.end(), payload, payload + payloadSize);

    PVASearchRequest request;
    BufferReader reader(packet.data(), packet.size());
    if(!request.deserialize(reader))
    {
        PVA_LOG(LogLevel::WARN, "Ignoring malformed TCP SEARCH (%u bytes)\n", payloadSize);
        return true;                     // keep the connection
    }

    bool tcp = false;
    for(std::size_t i = 0; i < request.protocols.size(); ++i)
        if(request.protocols[i] == "tcp")
            tcp = true;
#if PARAS_PROTO_SPVA
    /* SPVA (spec 12.2): a client asking for "tls" gets the TLS port when this
     * server has one; one protocol per reply. */
    bool tls = false;
    for(std::size_t i = 0; i < request.protocols.size(); ++i)
        if(request.protocols[i] == "tls" && searchTlsPort_ != 0)
            tls = true;
    if(!tcp && !tls && !request.protocols.empty())
        return true;
#else
    if(!tcp && !request.protocols.empty())
        return true;
#endif

    std::vector<uint32_t> ids;
    for(std::size_t i = 0; i < request.channels.size(); ++i)
    {
        const PVASearchRequest::Channel& ch = request.channels[i];
        if(database.exists(ch.channelName) ||
           RpcServiceRegistry::find(ch.channelName) != 0)
            ids.push_back(static_cast<uint32_t>(ch.searchInstanceID));
    }
    const bool discoveryPing = request.channels.empty() && (request.flags & 0x01) != 0;
    if(ids.empty() && !discoveryPing)
        return true;                     // nothing here: no reply, as over UDP

    /* searchResponse, little-endian as announced in SET_BYTE_ORDER:
     *   guid[12], int seq, byte addr[16], short port, string "tcp",
     *   bool found, short count, int ids[count]
     * The address is IPv4-mapped 0.0.0.0: the client uses the address of
     * this TCP connection's peer (this server). */
    std::vector<uint8_t> msg(8);
    msg.insert(msg.end(), searchGuid_, searchGuid_ + 12);
    auto u16 = [&msg](uint16_t v) { msg.push_back(uint8_t(v)); msg.push_back(uint8_t(v >> 8)); };
    auto u32 = [&msg](uint32_t v) { for(int s = 0; s < 32; s += 8) msg.push_back(uint8_t(v >> s)); };
    u32(static_cast<uint32_t>(request.searchSequenceID));
    for(int i = 0; i < 16; ++i)
        msg.push_back(i == 10 || i == 11 ? 0xFF : 0x00);
#if PARAS_PROTO_SPVA
    if(tls)
    {
        u16(searchTlsPort_);
        msg.push_back(3); msg.push_back('t'); msg.push_back('l'); msg.push_back('s');
    }
    else
#endif
    {
        u16(searchTcpPort_);
        msg.push_back(3); msg.push_back('t'); msg.push_back('c'); msg.push_back('p');
    }
    msg.push_back(ids.empty() ? 0 : 1);
    u16(static_cast<uint16_t>(ids.size()));
    for(std::size_t i = 0; i < ids.size(); ++i)
        u32(ids[i]);

    const uint32_t size = static_cast<uint32_t>(msg.size() - 8);
    msg[0] = 0xCA;
    msg[1] = 0x02;
    msg[2] = 0x40;                       // server-sent, little-endian, application
    msg[3] = CMD_SEARCH_RESPONSE;
    msg[4] = uint8_t(size); msg[5] = uint8_t(size >> 8);
    msg[6] = uint8_t(size >> 16); msg[7] = uint8_t(size >> 24);

    PVA_LOG(LogLevel::DEBUG, "TCP SEARCH: %u of %u channel(s) found\n",
            static_cast<unsigned>(ids.size()), static_cast<unsigned>(request.channels.size()));
    return sendAll(msg.data(), msg.size());
}
