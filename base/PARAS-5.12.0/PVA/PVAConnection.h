/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file PVAConnection.h
 * @brief One established PVA TCP session (server side).
 */

#ifndef PVACONNECTION_H_
#define PVACONNECTION_H_

#include <stdint.h>
#include <stddef.h>
#include "OSALAtomic.h"
#include <map>
#include <memory>
#include <vector>
#include <string>
#include <unordered_map>

#include "OSAL/OSALMutex.h"
#include "OSAL/OSALSocket.h"
#include "OSAL/OSALTask.h"
#include "IOC/IProcessVariable.h"
#include "BufferWriter.h"
#include "MonitorOutbox.h"
#include "PVAWire.h"
#include "PVDatabase.h"
#include "Serialization.h"
#include "Spva/PeerCredentials.h"
#include "Spva/SessionGate.h"
#include <deque>
#include <memory>

/**
 * @brief State of a channel on one connection: created, or destroyed by the
 *        client.
 */
enum class ChannelState
{
    CONNECTED,
    DESTROYED
};

/**
 * @brief State of one GET, PUT or PUT_GET request: INIT received, ready for
 *        requests, a request being processed, or destroyed.
 */
enum class RequestState
{
    INIT,
    READY,
    REQUEST_IN_PROGRESS,
    DESTROYED
};

/** @brief Connection liveness as seen by the echo/keep-alive logic. */
enum class ConnectionState
{
    CONNECTED,
    RESPONSIVE,
    UNRESPONSIVE,
    DISCONNECTED
};

/**
 * @brief One channel a client created on this connection: the client's and the
 *        server's IDs, the PV name, and its open requests and monitors.
 */
struct ChannelContext
{
    uint32_t clientChannelID;
    uint32_t serverChannelID;
    std::string channelName;

    ChannelState state;

    /** @brief GET/PUT request ID -> request state. */
    std::unordered_map<uint32_t, RequestState> requests;

    /**
     * @brief Monitor request ID -> started. false means INIT done but not
     *        STARTed (or STOPped); true means the request is in the monitor
     *        registry.
     */
    std::unordered_map<uint32_t, bool> monitors;
    /**
     * @brief Monitor queue size asked for at MONITOR INIT (pvRequest
     *        record[queueSize=N]); absent: 1, the latest value.
     */
    std::unordered_map<uint32_t, size_t> monitorQueueSizes;

    /**
     * @brief An empty, connected channel (the IDs and name are filled by
     *        CREATE_CHANNEL).
     */
    ChannelContext()
        : clientChannelID(0),
          serverChannelID(0),
          channelName(),
          state(ChannelState::CONNECTED)
    {
    }
};

/**
 * @brief Handles one established PVA TCP connection.
 *
 * Threads:
 *   - The receive thread (the one that calls handshake() and
 *     receiveNextMessage()) owns the socket and all channel/request state.
 *   - A monitor sender task, started on the first MONITOR START, is the only
 *     place monitor events are written to the socket. Producers anywhere in
 *     the process just queue into this connection's MonitorOutbox via
 *     publishMonitorUpdate().
 *   - Every frame is written under sendMutex_, so frames from the two
 *     threads never interleave on the wire.
 *
 * Lifetime: the socket must outlive the PVAConnection. The destructor stops
 * and joins the sender task, so destroy the connection before closing or
 * deleting the socket.
 */
class PVAConnection
{
public:
    PVAConnection(pva::osal::ITcpSocket* socket,
                  PVDatabase& db,
                  IProcessVariable& service);
    ~PVAConnection();

    bool handshake();

    /**
     * @brief Receive and dispatch one message.
     *
     * Returns false when the connection must be closed.
     */
    bool receiveNextMessage();

    /**
     * @brief Why the session ended (set on every path that ends it), and the
     *        last command received.
     *
     * Logged by the server when the connection closes.
     */
    const char* closeReason() const { return closeReason_; }
    /**
     * @brief True when the session ended because the client closed it (or the
     *        TCP connection went away): the normal end, not a fault.
     */
    bool closedByPeer() const { return closedByPeer_; }
    /**
     * @brief The command code of the last message received (logged with
     *        closeReason() when the connection closes).
     */
    uint8_t lastCommand() const { return lastCommand_; }

    // ---- Message handlers (public so tests can drive them directly) -------

    bool handleCreateChannel(const uint8_t* payload, uint32_t payloadSize);
    bool handleDestroyChannel(const uint8_t* payload, uint32_t payloadSize);
    bool handleGet(const uint8_t* payload, uint32_t payloadSize);
    bool handleGetDestroy(const uint8_t* payload, uint32_t payloadSize);
    bool handleCancelRequest(const uint8_t* payload, uint32_t payloadSize);
    bool handlePut(const uint8_t* payload, uint32_t payloadSize);
    bool handleEcho(const uint8_t* payload, uint32_t payloadSize);
    bool handleMonitor(const uint8_t* payload, uint32_t payloadSize);
    bool handleMonitorInit(const uint8_t* payload, uint32_t payloadSize);
    bool handleMonitorStart(uint32_t serverChannelID, uint32_t requestID);

    /**
     * @brief GET_FIELD (0x11): returns the type of a record or one of its
     *        fields (used by pvinfo).
     */
    bool handleGetField(const uint8_t* payload, uint32_t payloadSize);

    /**
     * @brief RPC (0x14): INIT, request and destroy for RPC services registered
     *        in RpcServiceRegistry and the built-in "server" channel (used by
     *        pvcall and pvlist \<server>).
     */
    bool handleRpc(const uint8_t* payload, uint32_t payloadSize);

    /**
     * @brief PUT_GET (0x0C): write a value and return the processed result.
     */
    bool handlePutGet(const uint8_t* payload, uint32_t payloadSize);

    /**
     * @brief ARRAY (0x0E): get, put, set and get the length of an array field.
     */
    bool handleArray(const uint8_t* payload, uint32_t payloadSize);

    /**
     * @brief SEARCH (0x03) over TCP: a client using this server as a name
     *        server (EPICS_PVA_NAME_SERVERS, e.g. p4p or pvxs with a TCP-only
     *        configuration).
     *
     * Answered on this connection with SEARCH_RESPONSE for the channels this
     * server has; `header` is the message's 8-byte header.
     */
    bool handleSearch(const uint8_t* header, const uint8_t* payload, uint32_t payloadSize);

    /**
     * @brief Server GUID and TCP port put in TCP search responses (PVAUDP sets
     *        them to the values its UDP responses and beacons carry).
     */
    void setSearchIdentity(const uint8_t guid[12], uint16_t tcpPort);

    /**
     * @brief ---- Secure PVA (PARAS_PROTO_SPVA) Who the client is: before
     *        handshake(), what the transport knows (peer address; TLS and the
     *        verified certificate for a TLS connection). ---- In a Secure PVA
     *        build the connection validation then adds the method the client
     *        selected (x509, ca or anonymous) and its account.
     *
     * (Declared in every build so the class layout never depends on the
     * configuration; only Secure PVA builds act on it.)
     */
    void setPeerCredentials(const paras::spva::PeerCredentials& peer) { peer_ = peer; }
    /**
     * @brief Who the client is: the authentication method and account from
     *        connection validation (ca, x509 or anonymous) and, for access
     *        security, its host.
     */
    const paras::spva::PeerCredentials& peerCredentials() const { return peer_; }

    /**
     * @brief TLS port put in TCP search replies to a client asking for "tls"
     *        (0: this server has no TLS listener).
     */
    void setTlsSearchPort(uint16_t port) { searchTlsPort_ = port; }

    /**
     * @brief Secure PVA builds: the certificate-status state of this session
     *        (Spva/SessionGate.h).
     *
     * While it is paused, requests other than ECHO are held in arrival order
     * and monitor updates wait; they continue when it resumes (noticed at the
     * next message or receive timeout, at most ECHO_TIMEOUT_SECONDS later). Set
     * before run().
     */
    void setSessionGate(const std::shared_ptr<paras::spva::SessionGate>& gate) { gate_ = gate; }

    // ---- Response senders --------------------------------------------------

    bool sendCreateChannelResponse(uint32_t clientChannelID,
                                   uint32_t serverChannelID);
    bool sendDestroyChannelResponse(uint32_t clientChannelID,
                                    uint32_t serverChannelID,
                                    bool ok);
    bool sendGetInitResponse(uint32_t serverID, uint32_t requestID);
    bool sendGetValueResponse(const TypeDef& type,
                              const PVValue& genericValue,
                              uint32_t requestID);
    bool sendPutInitResponse(uint32_t requestID, const TypeDef& type);
    bool sendPutResponse(
        uint32_t requestID,
        bool ok,
        const std::string& message = std::string());
    bool sendPutGetResponse(uint32_t requestID,
                            const TypeDef& type,
                            const PVValue& value);
    bool sendMonitorInitResponse(const TypeDef& type, uint32_t requestID);
    bool sendMonitorEvent(const TypeDef& type,
                          const PVValue& value,
                          const BitSet& changed,
                          uint32_t requestID,
                          const BitSet& overrun = BitSet());
    bool sendEchoMessage(const uint8_t* payload, uint32_t payloadSize);
    bool sendEchoRequest();

    // ---- Monitor publication -----------------------------------------------

    /**
     * @brief Queue a monitor update for every client subscribed to
     *        `channelName`.
     *
     * Never blocks on the network, so it is safe to call from the scanner.
     *
     * `sequence` must come from PVDatabase::nextUpdateSequence(), taken
     * inside the same withRecord() callback that copied `value`. The first
     * overload reports every field as changed.
     */
    static void publishMonitorUpdate(const std::string& channelName,
                                     const TypeDef& type,
                                     const PVValue& value,
                                     uint64_t sequence);
    static void publishMonitorUpdate(const std::string& channelName,
                                     const TypeDef& type,
                                     const PVValue& value,
                                     const BitSet& changed,
                                     uint64_t sequence);

    /**
     * @brief Whether PUT, PUT_GET and ARRAY puts publish the changed record to
     *        PVA monitors from this connection (default: yes).
     *
     * An application whose IOC reports every processing, puts included, with
     * EPICS monitor semantics (PARASIOC's event publisher through
     * paras::MonitorFanout) turns this off, so each put reaches PVA monitors
     * once, filtered by MDEL/ADEL.
     */
    static void setPublishOwnPuts(bool publish);
    static bool publishOwnPuts();

    /** @brief Registry inspection for tests and diagnostics. */
    static std::size_t monitorRegistrationCount(const PVAConnection* connection,
                                                const std::string& channelName,
                                                uint32_t requestID);
    static std::size_t monitorRegistrationTotal();

    /**
     * @brief True when this connection has no queued or in-flight monitor
     *        event.
     */
    bool monitorDeliveryIdle() const;

    ChannelContext* findChannel(uint32_t serverChannelID);

    /**
     * @brief True if any channel of this connection has a GET/PUT request or a
     *        monitor with this ID.
     *
     * Request IDs must be unique per connection.
     */
    bool requestIdInUse(uint32_t requestID) const;

    /**
     * @brief Open channels, keyed by server channel ID.
     *
     * Receive thread only.
     */
    std::unordered_map<uint32_t, ChannelContext> channels;

    /** @brief Byte order negotiated in the handshake for message payloads. */
    Endian endian;

private:
    /**
     * @brief What recvHeaderTimed() got: a header, a receive timeout (time to
     *        send an echo), or an error (the connection is over).
     */
    enum class RecvHeaderResult
    {
        Ok,
        Timeout,
        Error
    };

    PVAConnection(const PVAConnection&);
    PVAConnection& operator=(const PVAConnection&);

    uint8_t searchGuid_[12];
    uint16_t searchTcpPort_;

    paras::spva::PeerCredentials peer_;
    uint16_t searchTlsPort_ = 0;

    /**
     * @brief Secure PVA: session pause (setSessionGate).
     *
     * Present in every build so the class layout never depends on the
     * configuration.
     */
    std::shared_ptr<paras::spva::SessionGate> gate_;
    /**
     * @brief A message kept while the session is paused (Secure PVA certificate
     *        status): its header and payload, replayed in order when the
     *        session resumes.
     */
    struct HeldMessage
    {
        uint8_t header[8];
        std::vector<uint8_t> payload;
    };
    std::deque<HeldMessage> held_;
    std::size_t heldBytes_ = 0;
    pva::osal::Atomic<bool> closing_{false};

    /** @brief Handle one complete message (the command switch). */
    bool dispatchMessage(const uint8_t* header, uint8_t command,
                         const uint8_t* payload, uint32_t payloadSize);
    /**
     * @brief Secure PVA builds: keep a message while paused / replay the
     *        oldest.
     */
    bool holdMessage(const uint8_t* header, const uint8_t* payload, uint32_t payloadSize);
    bool replayHeldMessage();

    /**
     * @brief Secure PVA builds: read the client's CONNECTION_VALIDATION reply
     *        into peer_.
     *
     * False (with the reason) when the client may not continue.
     */
    bool readValidationReply(const uint8_t* payload, uint32_t payloadSize, std::string& error);

    /**
     * @brief Access security: "" if this client may read (write false) or write
     *        the channel, else why not (for the request's error status).
     */
    std::string accessRefusal(const std::string& channel, bool write) const;

    bool sendByteOrder();
    bool sendValidationRequest();
    bool receiveValidationResponse();
    RecvHeaderResult recvHeaderTimed(uint8_t* header);

    /**
     * @brief Write a complete buffer under sendMutex_.
     *
     * On any failure the stream is marked broken and every later send fails
     * immediately.
     */
    bool sendAll(const uint8_t* data, size_t len);
    bool recvAll(uint8_t* data, size_t len);
    void markStreamBroken();

    /**
     * @brief Payload size from an 8-byte header, in the byte order the header
     *        declares (flags bit 7).
     */
    static uint32_t messageSize(const uint8_t* header);

    /** @brief Buffer size for a reply carrying `value`. */
    static std::size_t responseCapacity(const PVValue& value);

    /**
     * @brief Buffer size for a reply about record `name`, allowing for a write
     *        of `incomingBytes`.
     */
    std::size_t recordCapacity(const std::string& name, std::size_t incomingBytes);

    /**
     * @brief Send one complete frame (header + payload) under the send mutex.
     */
    bool sendFrame(uint8_t command, const uint8_t* payload, std::size_t size);

    /**
     * @brief Answer one request (GET, PUT, MONITOR, ...) with an error status;
     *        the connection and its other channels stay up.
     */
    bool sendRequestError(uint8_t command, uint32_t requestID, uint8_t subcommand, const std::string& error);

    /**
     * @brief Publish the record's current value to monitor subscribers: all
     *        fields when `changed` is null, otherwise `changed` plus every
     *        field that differs from `before` (when given), so alarm and
     *        timeStamp updates made by record processing reach the subscribers.
     */
    void publishRecord(const std::string& name, const BitSet* changed,
                       const PVValue* before = nullptr);

    /** @brief Full changed set + complete value of a record. */
    bool writeFullValue(BufferWriter& out, const std::string& name);

    /** @brief Built-in "server" channel: operations "channels" and "info". */
    bool serverInformation(const PVValue& arguments, TypeDef& type,
                           PVValue& result, std::string& error);

    bool startMonitorSender();
    void monitorSenderLoop();

    pva::osal::ITcpSocket* socket_;
    pva::osal::IMutex* sendMutex_;  ///< recursive: frame builders nest sendAll()
    PVDatabase& database;
    IProcessVariable& pvService;

    /** @brief Receive-thread state. */
    bool endianNegotiated;
    ConnectionState connState;
    bool echoPending;
    unsigned unansweredEchoes;
    const char* closeReason_ = nullptr;
    bool closedByPeer_ = false;
    uint8_t lastCommand_ = 0;
    uint32_t nextServerChannelID;

    /**
     * @brief Written by whichever thread sees a send fail; read by all senders.
     */
    pva::osal::Atomic<bool> streamBroken_;

    /** @brief Receive buffer, grown to the largest message so far. */
    std::vector<uint8_t> receiveBuffer_;

    /** @brief ARRAY request ID -> array field path. */
    std::map<uint32_t, std::string> arrayFields_;

    /**
     * @brief Introspection cache for FieldDesc received from this client (RPC).
     */
    pvawire::IntrospectionCache introspection_;

    /** @brief Monitor delivery: shared with the process-wide registry. */
    std::shared_ptr<MonitorOutbox> monitorOutbox_;
    pva::osal::ITask* monitorSender_;
};

#endif /* PVACONNECTION_H_ */
