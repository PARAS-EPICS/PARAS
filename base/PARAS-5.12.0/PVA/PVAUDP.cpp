// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file PVAUDP.cpp
 * @brief The pvAccess UDP side: name searches (clients broadcast "who has X?",
 *        default port 5076) and beacons (the server announces itself, so
 *        clients reconnect quickly after a restart).
 *
 * A search is answered only for names this IOC serves, with the TCP (or TLS)
 * address to connect to.
 */
#include "PVAUDP.h"
#include "Spva/SpvaBuild.h"
#include "PVARpc.h"
#include "Registry/PARASRegistry.h"
#include "PVAWire.h"
#include "PVAProtocol.h"
#include "OSAL/OSALTimerEvent.h"
#include <cstdlib>
#include <cstring>
#include <sstream>
#include "PVALog.h"

#include "NTScalarType.h"
#include "OSAL/OSALTask.h"
#include "OSAL/OSALTime.h"
#include "OSAL/OSALAtomic.h"
#include "IOC/IProcessVariable.h"

#include <cstring>

#if PARAS_PROTO_SPVA
#include "Spva/TlsContext.h"
#endif

#define PVA_PORT 5076
#define MAX_PACKET 1500


namespace
{
/**
 * @brief When this process's PVA server opened (openTCP): the IOC's start, for
 *        logs.
 */
uint64_t serverStartMs()
{
    static const uint64_t start = pva::osal::monotonicMilliseconds();
    return start;
}

/** @brief splitmix64: spreads every input bit over the whole output word. */
uint64_t mix64(uint64_t x)
{
    x += 0x9E3779B97F4A7C15ULL;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31);
}

/**
 * @brief A GUID for this server, different for every server and every start, as
 *        pvAccess requires: clients use it to tell servers apart (a restarted
 *        server has a new GUID, so clients reconnect at once; two servers with
 *        the same PV are reported as such).
 *
 * Like pvxs it is built from the start time and local, changing values: the
 * wall clock (if set), the microsecond monotonic clock, this object's address,
 * a per-process counter, and a stack address. It needs to be unique, not
 * secret, so no entropy source is used.
 */
void makeServerGuid(uint8_t guid[12], const void* self)
{
    static pva::osal::Atomic<uint32_t> counter;
    const uint32_t n = ++counter;

    pva::osal::TimeStamp now = {};
    pva::osal::getCurrentTime(now);
    const uint64_t mono = pva::osal::monotonicMicroseconds();
    uint64_t noise = reinterpret_cast<uintptr_t>(&now);   /* stack address */

    const uint64_t a = mix64(static_cast<uint64_t>(now.secondsPastEpoch) ^
                             (static_cast<uint64_t>(now.nanoseconds) << 32) ^ mono);
    const uint64_t b = mix64(a ^ reinterpret_cast<uintptr_t>(self) ^
                             (static_cast<uint64_t>(n) << 40) ^ noise);

    /* First 4 bytes: seconds of the start time, as pvxs does (readable in
     * a capture); the other 8 from the mixed values. */
    const uint32_t secs = static_cast<uint32_t>(now.secondsPastEpoch != 0 ?
                          now.secondsPastEpoch : static_cast<int64_t>(mono / 1000000u));
    for(int i = 0; i < 4; ++i)
        guid[i] = static_cast<uint8_t>(secs >> (24 - 8 * i));
    for(int i = 0; i < 8; ++i)
        guid[4 + i] = static_cast<uint8_t>(b >> (56 - 8 * i));
}
} // namespace

/**
 * @brief The PVA server.
 *
 * Its GUID, sent in search replies and beacons, is made here, new for every
 * server and start (makeServerGuid). At DEBUG level it also dumps the NTScalar
 * type description, for protocol debugging.
 */
PVAUDP::PVAUDP(PVDatabase& db,IProcessVariable& service):running_(false),database(db),service_(service)
{
    sockfd = nullptr;
    localPort =0;
    udpTask = nullptr;
    tcpTask = nullptr;
        makeServerGuid(serverGUID, this);
        tcpListenSocket = nullptr;
        TypeDef nt = NTScalarType::build(
                true,   // display
                true,   // form
                true,   // control
                true    // valueAlarm
            );
        PVA_LOG(LogLevel::DEBUG,
                "g_logLevel %d ...",
                static_cast<int>(g_logLevel));
            PVA_LOG(LogLevel::DEBUG,"\n===== OM SAI NTScalar TypeDef =====\n");

            nt.dump();

            PVA_LOG(LogLevel::DEBUG,"============================\n");
            uint8_t buffer[4096];

               BufferWriter out(
                   buffer,
                   sizeof(buffer));

               PVA_LOG(LogLevel::DEBUG,"\n===== FieldDesc =====\n");

               if(!Serialization::writeFieldDesc(
                      out,
                      nt.root()))
               {
                   PVA_LOG(LogLevel::DEBUG,"writeFieldDesc FAILED\n");
                   return ;
               }

               size_t length = out.position();

               PVA_LOG(LogLevel::DEBUG,"FieldDesc size = %zu bytes\n", length);

               for(size_t i = 0; i < length; ++i)
               {
                   PVA_LOG(LogLevel::DEBUG,"%02X ", buffer[i]);

                   if((i + 1) % 16 == 0)
                       PVA_LOG(LogLevel::DEBUG,"\n");
               }

               if(length % 16 != 0)
                   PVA_LOG(LogLevel::DEBUG,"\n");

               PVA_LOG(LogLevel::DEBUG,"====================\n");

}

/** @brief Closes the sockets and tasks (close()). */
PVAUDP::~PVAUDP()
{
    close();
    /* Kept to the end: a TLS session still being admitted may use it. */
    delete gatesMutex_;
}

/**
 * @brief Open the UDP search port (shared with other servers on the host) with
 *        broadcast enabled.
 */
bool PVAUDP::open(uint16_t port)
{
    pva::osal::IUdpSocket* socket =
        pva::osal::createUdpSocket();

    if(socket == nullptr)
        return false;

    if(!socket->bind(port))
    {
        delete socket;
        PVA_LOG(LogLevel::ERROR,"Bind returned false");
        return false;
    }

    if(!socket->setBroadcastEnabled(true))
    {
        delete socket;
        PVA_LOG(LogLevel::ERROR,"setBroadcastEnabled returned false");
        return false;
    }

    sockfd = socket;
    localPort = port;

    return true;
}
/**
 * @brief Start the server's tasks: UDP searches, TCP accept, TLS accept (Secure
 *        PVA builds with an identity) and beacons.
 */
void PVAUDP::run()
{
    if(running_.exchange(true))
        return;

    udpTask = pva::osal::createTask([this]()
    {
        while(running_.load())
            receivePacket();
    }, "PVAUdpRx", 0, pva::osal::kPriorityNetworkLow);

    tcpTask = pva::osal::createTask([this]()
    {
        while(running_.load())
            acceptTCP();
    }, "PVATcpAccept", 0, pva::osal::kPriorityNetworkLow);

#if PARAS_PROTO_SPVA
    if(tlsListenSocket_ != nullptr)
    {
        tlsTask_ = pva::osal::createTask([this]()
        {
            while(running_.load())
                acceptTLS();
        }, "PVATlsAccept", 0, pva::osal::kPriorityNetworkLow);
        if(tlsTask_ != nullptr && !tlsTask_->start())
        {
            delete tlsTask_;
            tlsTask_ = nullptr;
        }
    }
#endif

    beaconTimer_ = pva::osal::createTimerEvent();
    if(beaconTimer_ != nullptr)
    {
        beaconTask_ = pva::osal::createTask([this]() { beaconLoop(); }, "PVABeacon", 0, pva::osal::kPriorityNetworkLow);
        if(beaconTask_ != nullptr && !beaconTask_->start())
        {
            delete beaconTask_;
            beaconTask_ = nullptr;
        }
    }

    if(udpTask != nullptr && !udpTask->start())
    {
        delete udpTask;
        udpTask = nullptr;
    }
    if(tcpTask != nullptr && !tcpTask->start())
    {
        delete tcpTask;
        tcpTask = nullptr;
    }
}
/**
 * @brief One datagram: check the header and dispatch by command (beacon, search
 *        request, search response).
 */
bool PVAUDP::receivePacket()
{
    uint8_t buffer[MAX_PACKET];

    if(sockfd == nullptr)
        return false;

    uint16_t sourcePort = 0;
    char ip[32] = {0};

    int n = sockfd->receiveFrom(
        buffer,
        sizeof(buffer),
        ip,
        sizeof(ip),
        sourcePort);

    if(n <= 0)
        return false;

    uint8_t cmd;

    if(!parseHeader(buffer, n, cmd))
        return false;

    PVA_LOG(
        LogLevel::DEBUG,
        "UDP packet: %s:%u len=%d command=0x%02X",
        ip,
        sourcePort,
        n,
        cmd);

    switch(cmd)
    {
        case 0:
            PVA_LOG(
                LogLevel::DEBUG,
                ">>> Dispatching to onBeacon()");

            onBeacon(
                buffer,
                n,
                ip);
            break;

        case 3:
            PVA_LOG(
                LogLevel::DEBUG,
                ">>> Dispatching to onSearchRequest()");

            onSearchRequest(
                buffer,
                n,
                ip,
                sourcePort);

            break;

        case 4:
            PVA_LOG(
                LogLevel::DEBUG,
                ">>> Dispatching to onSearchResponse()");

            onSearchResponse(
                buffer,
                n,
                ip);
            break;

        default:
            PVA_LOG(
                LogLevel::DEBUG,
                "Unknown PVA command: 0x%02X",
                cmd);
            break;
    }

    return true;
}
/**
 * @brief The command code of a datagram, after checking its length and the
 *        magic byte.
 *
 * @return false for anything that is not a pvAccess message
 */
bool PVAUDP::parseHeader(const uint8_t* packet,
                         size_t len,
                         uint8_t& cmd)
{
    if(len < 8)
        return false;

    if(packet[0] != 0xCA)
        return false;

    cmd = packet[3];

    return true;
}
/**
 * @brief Send a search for one name (reply required, protocol "tcp"), as a
 *        client would.
 *
 * Nothing in the IOC calls it; kept for debugging.
 */
bool PVAUDP::sendSearch(const std::string& pv)
{
    PVASearchRequest request;

    /*
     * Search sequence ID.
     *
     * Increment this for every new search.
     */
    request.searchSequenceID = 1;

    /*
     * Reply required.
     */
    request.flags = 0x01;

    /*
     * We support TCP.
     */
    request.addProtocol("tcp");

    request.setResponsePort(localPort);

    /*
     * Search instance ID = 1
     */
    if(!request.addChannel(1, pv))
    {
        PVA_LOG(LogLevel::DEBUG,"Failed to add channel: %s\n",
               pv.c_str());

        return false;
    }

    /*
     * Serialize complete PVA message.
     */
    uint8_t packet[MAX_PACKET];

    BufferWriter writer(packet,
                        sizeof(packet));

    if(!request.serialize(writer))
    {
        PVA_LOG(LogLevel::DEBUG,"Failed to serialize Search Request\n");
        return false;
    }

    size_t packetLen = writer.position();

    PVA_LOG(LogLevel::DEBUG,"\n===== Sending PVA Search =====\n");
    PVA_LOG(LogLevel::DEBUG,"PV           : %s\n", pv.c_str());
    PVA_LOG(LogLevel::DEBUG,"Sequence     : %d\n",
           request.searchSequenceID);
    PVA_LOG(LogLevel::DEBUG,"Instance ID  : 1\n");
    PVA_LOG(LogLevel::DEBUG,"Packet size  : %zu\n", packetLen);

    /*
     * Print raw packet.
     */
    for(size_t i = 0; i < packetLen; ++i)
    {
        PVA_LOG(LogLevel::DEBUG,"%02X ", packet[i]);

        if((i + 1) % 16 == 0)
            PVA_LOG(LogLevel::DEBUG,"\n");
    }

    PVA_LOG(LogLevel::DEBUG,"\n");

    /*
     * Send to local PVXS discovery port.
     *
     * Your IOC is on the same machine.
     */
    if(sockfd == nullptr)
        return false;

    int sent = sockfd->sendTo(
        packet,
        packetLen,
        "10.143.112.255",
        PVA_PORT);

    if(sent < 0)
    {
        PVA_LOG(LogLevel::DEBUG,"Failed to send UDP Search Request\n");
        return false;
    }

    PVA_LOG(LogLevel::DEBUG,"Search Request sent: %d bytes\n",
           sent);

    return static_cast<size_t>(sent) == packetLen;
}


/** @brief Another server's beacon: decoded and logged (DEBUG) only. */
void PVAUDP::onBeacon(const uint8_t* packet,
                      size_t len,
                      const char* ip)
{
    BufferReader reader(packet, len);

    PVABeacon beacon;

    if(!beacon.deserialize(reader))
    {
        PVA_LOG(LogLevel::DEBUG,"Invalid Beacon received from %s\n", ip);
        return;
    }

    PVA_LOG(LogLevel::DEBUG,"Beacon received from %s", ip);

    beacon.print();
}



/**
 * @brief A client's search: answer with the names this IOC has, one reply per
 *        search, to the address the client asked for.
 *
 * "tls" is answered (and preferred) when this server has a TLS listener. The
 * reply's address is 0.0.0.0 (IPv4-mapped): "connect to where this reply came
 * from", right on every interface. A search with no names (pvlist) is answered
 * only when a reply is required.
 */
void PVAUDP::onSearchRequest(
        const uint8_t* packet,
        size_t len,
        const char* ip,
        uint16_t sourcePort)
{
    PVA_LOG(LogLevel::DEBUG,"\n===== PVA Search Request =====\n");

    PVA_LOG(LogLevel::DEBUG,"From        : %s\n", ip);
    PVA_LOG(LogLevel::DEBUG,"Source Port : %u\n", sourcePort);
    PVA_LOG(LogLevel::DEBUG,"Packet Size : %zu\n", len);

    BufferReader reader(packet, len);

    PVASearchRequest request;
    PVA_LOG(LogLevel::DEBUG, "Search packet bytes:");

    char hex[256];
    size_t pos = 0;

    for(size_t i = 0; i < len && pos + 4 < sizeof(hex); ++i)
    {
        pos += snprintf(
            hex + pos,
            sizeof(hex) - pos,
            "%02X ",
            packet[i]);
    }

    PVA_LOG(LogLevel::DEBUG, "%s", hex);

    if(!request.deserialize(reader))
    {
        PVA_LOG(LogLevel::DEBUG,"Invalid PVA Search Request\n");
        return;
    }

    request.print();

    /*
     * Response destination
     */

    uint16_t responsePort;

    if(request.responsePort != 0)
        responsePort = request.responsePort;
    else
        responsePort = sourcePort;

    PVA_LOG(LogLevel::DEBUG,"Response Port : %u\n",
           responsePort);

    /*
     * Check protocol
     */

    bool tcpSupported = false;
    bool tlsSupported = false;

    for(size_t i = 0;
        i < request.protocols.size();
        ++i)
    {
        PVA_LOG(LogLevel::DEBUG,"Requested protocol: %s\n",
               request.protocols[i].c_str());

        if(request.protocols[i] == "tcp")
            tcpSupported = true;
#if PARAS_PROTO_SPVA
        /* SPVA (spec 12.2): "tls" is answered when this server has a TLS
         * listener, and then preferred over "tcp" (one protocol per reply). */
        if(request.protocols[i] == "tls" && tlsPort() != 0)
            tlsSupported = true;
#endif
    }

    if(!tcpSupported && !tlsSupported)
    {
        PVA_LOG(LogLevel::DEBUG,"No supported protocol in Search Request\n");
        return;
    }

    /*
     * Build response
     */

    PVASearchResponse response;

    memset(response.serverAddress, 0, 16);

    /* IPv4-mapped 0.0.0.0: the client connects to the address the reply came
     * from, which is correct on every host and interface. */
    response.serverAddress[10] = 0xFF;
    response.serverAddress[11] = 0xFF;


    memcpy(response.guid,
           serverGUID,
           sizeof(response.guid));

    response.searchSequenceID =
        request.searchSequenceID;

    response.serverPort = tcpPort_;

    response.protocol = "tcp";
#if PARAS_PROTO_SPVA
    if(tlsSupported)
    {
        response.serverPort = tlsPort();
        response.protocol = "tls";
    }
#endif

    response.found = 0;

    /*
     * Search ALL requested channels
     */

    for(size_t i = 0;
        i < request.channels.size();
        ++i)
    {
        const PVASearchRequest::Channel& channel =
            request.channels[i];

        PVA_LOG(LogLevel::DEBUG,"\nRequested PV      : %s\n",
               channel.channelName.c_str());

        PVA_LOG(LogLevel::DEBUG,"Search Instance ID: %u\n",
               channel.searchInstanceID);

        if(database.exists(channel.channelName) ||
           RpcServiceRegistry::find(channel.channelName) != 0)
        {
            PVA_LOG(LogLevel::DEBUG,"PV FOUND: %s\n",
                   channel.channelName.c_str());

            /*
             * IMPORTANT:
             * use this channel's ID,
             * not request.channels[0].
             */

            response.searchInstanceIDs.push_back(
                channel.searchInstanceID);

            response.found = 1;
        }
        else
        {
            PVA_LOG(LogLevel::DEBUG,"PV NOT FOUND: %s\n",
                   channel.channelName.c_str());
        }
    }

    /*
     * Nothing found
     */

    /* A search naming no channels with "reply required" (flags bit 0) is a
     * server-discovery ping (pvlist): answer it with no channel IDs. */
    const bool discoveryPing = request.channels.empty() && (request.flags & 0x01) != 0;
    if(response.searchInstanceIDs.empty() && !discoveryPing)
    {
        PVA_LOG(LogLevel::DEBUG,"No requested PVs found\n");
        PVA_LOG(LogLevel::DEBUG,"===============================\n");
        return;
    }

    /*
     * Serialize
     */

    response.print();

    uint8_t responseBuffer[1024];

    BufferWriter writer(
        responseBuffer,
        sizeof(responseBuffer));

    if(!response.serialize(writer))
    {
        PVA_LOG(LogLevel::DEBUG,"Failed to serialize PVA Search Response\n");
        return;
    }

    size_t responseLen =
        writer.position();

    PVA_LOG(LogLevel::DEBUG,"Search Response size: %zu bytes\n",
           responseLen);

    PVA_LOG(
        LogLevel::DEBUG,
        "Search Response bytes:");

    char responseHex[2048];
    size_t responsePos = 0;

    for(size_t i = 0;
        i < responseLen &&
        responsePos + 4 < sizeof(responseHex);
        ++i)
    {
        responsePos += snprintf(
            responseHex + responsePos,
            sizeof(responseHex) - responsePos,
            "%02X ",
            responseBuffer[i]);
    }

    PVA_LOG(
        LogLevel::DEBUG,
        "%s",
        responseHex);

    /*
     * Destination
     */

    if(sockfd == nullptr)
        return;

    int sent = sockfd->sendTo(
        responseBuffer,
        responseLen,
        ip,
        responsePort);

    if(sent < 0)
    {
        PVA_LOG(LogLevel::DEBUG,"Failed to send Search Response\n");
        return;
    }

    PVA_LOG(LogLevel::DEBUG,"Search Response sent to "
           "%s:%u (%d bytes)\n",
           ip,
           responsePort,
           sent);

    PVA_LOG(LogLevel::DEBUG,"===============================\n");
}

/**
 * @brief A search response (to sendSearch): decoded and logged (DEBUG) only.
 */
void PVAUDP::onSearchResponse(const uint8_t* packet,
                              size_t len,
                              const char* ip)
{
    PVA_LOG(LogLevel::DEBUG,"\nSearch Response from %s (%zu bytes)\n",
           ip,
           len);

    BufferReader reader(packet, len);

    PVASearchResponse response;

    if(!response.deserialize(reader))
    {
        PVA_LOG(LogLevel::DEBUG,"Invalid PVA Search Response\n");
        return;
    }

    /*
     * The client must verify that the protocol
     * is one it supports.
     */
    if(!response.isProtocolSupported("tcp"))
    {
        PVA_LOG(LogLevel::DEBUG,"Unsupported protocol: %s\n",
               response.protocol.c_str());

        return;
    }

    response.print();
}
/**
 * @brief Stop: signal every task (they use bounded waits), join them, then
 *        close the sockets they use.
 *
 * Running sessions keep their own TLS objects.
 */
void PVAUDP::close()
{
    // Workers use bounded receive/accept waits. Signal them and let them exit
    // before closing/deleting the socket objects they access.
    running_.store(false);

    if(beaconTask_ != nullptr)
    {
        beaconTimer_->stop();   // releases wait() in beaconLoop()
        beaconTask_->join();
        delete beaconTask_;
        beaconTask_ = nullptr;
    }
    delete beaconTimer_;
    beaconTimer_ = nullptr;

    if(udpTask != nullptr)
    {
        udpTask->join();
        delete udpTask;
        udpTask = nullptr;
    }
    if(tcpTask != nullptr)
    {
        tcpTask->join();
        delete tcpTask;
        tcpTask = nullptr;
    }
#if PARAS_PROTO_SPVA
    if(tlsTask_ != nullptr)
    {
        tlsTask_->join();
        delete tlsTask_;
        tlsTask_ = nullptr;
    }
    if(tlsListenSocket_ != nullptr)
    {
        tlsListenSocket_->close();
        delete tlsListenSocket_;
        tlsListenSocket_ = nullptr;
    }
    /* Sessions already running keep their own SSL objects (OpenSSL counts
     * references to the context), so the context can go now. */
    ownWatch_.reset();
#if PARAS_SPVA_STATUS
    delete statusMonitor_;
#endif
    statusMonitor_ = nullptr;
    delete tls_;
    tls_ = nullptr;
#endif

    if(sockfd != nullptr)
    {
        sockfd->close();
        delete sockfd;
        sockfd = nullptr;
    }
    if(tcpListenSocket != nullptr)
    {
        tcpListenSocket->close();
        delete tcpListenSocket;
        tcpListenSocket = nullptr;
    }
}


/**
 * @brief Listen for TCP connections on the configured port or, if another
 *        server already has it, on one the OS picks, announced in search
 *        replies and beacons (as pvxs does).
 */
bool PVAUDP::openTCP(uint16_t port)
{
    (void)serverStartMs();   // the IOC's start, for the session log
    if(tcpListenSocket != nullptr)
        return true;
    /* The configured port, or (another server has it) one the OS picks,
     * announced in search responses and beacons, as pvxs does. The UDP
     * search port is shared between servers. */
    tcpListenSocket = pva::osal::listenTcp(port, 16, tcpPort_);
    if(tcpListenSocket == nullptr)
        return false;
    // For the shell's listRPC: this IOC serves PVA (Shell/IOCCommands.cpp).
    PARASRegistry::instance().add("protocol-server", "pva", this);

    if(tcpPort_ != port)
        PVA_LOG(LogLevel::WARN,
                "PVA TCP port %u is in use (another IOC?); serving on port %u",
                (unsigned)port, (unsigned)tcpPort_);
    PVA_LOG(LogLevel::DEBUG,
            "PVA TCP server listening on port %u\n",
            (unsigned)tcpPort_);

#if PARAS_PROTO_SPVA
    if(!openTLS())
    {
        tcpListenSocket->close();
        delete tcpListenSocket;
        tcpListenSocket = nullptr;
        return false;
    }
#endif
    return true;
}

/**
 * @brief Accept one client and immediately hand its lifetime to a detached
 *        worker.
 *
 * On any task-creation failure, this function remains responsible for closing
 * and deleting the accepted socket because ownership was never transferred.
 */
void PVAUDP::acceptTCP()
{
    if(tcpListenSocket == nullptr)
        return;

    pva::osal::ITcpSocket* clientSocket =
        tcpListenSocket->accept();

    if(clientSocket == nullptr)
    {
        // nullptr is also the normal result of the Linux listener's bounded
        // wait when no client is pending. The OSAL backend reports genuine
        // socket errors with their errno; do not label every timeout a failure.
        return;
    }

    /*
     * Hand the connection to an independently managed worker. The
     * detached worker owns its callable/context; deleting the temporary
     * ITask wrapper must not join the long-lived client connection.
     */

    pva::osal::ITask* task =
        pva::osal::createTask(
            [this, clientSocket]()
            {
                this->serviceConnection(clientSocket);
            },
            "PVAClient",
            0, pva::osal::kPriorityNetwork);

    if(task)
    {
        if(!task->startDetached())
        {
            delete task;
            clientSocket->close();
            delete clientSocket;
        }
        else
        {
            delete task;
        }
    }
    else
    {
        clientSocket->close();
        delete clientSocket;
    }
}

/**
 * @brief Owns the accepted socket for the complete PVA session: handshake,
 *        message loop, and final close/delete.
 *
 * The PVAConnection lives in an inner scope so it (and its monitor sender task)
 * is destroyed before the socket is closed: the sender may still be writing to
 * the socket until the destructor joins it.
 */
void PVAUDP::serviceConnection(
        pva::osal::ITcpSocket* clientSocket)
{
    if(clientSocket == nullptr)
        return;

    paras::spva::PeerCredentials peer;
    char address[64] = "";
    if(clientSocket->peerAddress(address, sizeof(address)))
        peer.peer = address;
    serviceSession(clientSocket, peer);
}

/**
 * @brief One client connection, on its own task: handshake, then messages until
 *        it closes.
 *
 * One log line per closed session with the reason: INFO when the client closed
 * it, WARN for anything else.
 */
void PVAUDP::serviceSession(pva::osal::ITcpSocket* clientSocket,
                            const paras::spva::PeerCredentials& peer,
                            const std::shared_ptr<paras::spva::SessionGate>& gate)
{
    (void)peer;     // used by the access control of Secure PVA builds
    (void)gate;

    PVA_LOG(LogLevel::DEBUG,
            "\n===== PVA TCP Connection =====\n");

    static pva::osal::Atomic<unsigned> connectionCounter(0);
    const unsigned number = ++connectionCounter;
    const uint64_t startMs = pva::osal::monotonicMilliseconds();

    {
        PVAConnection connection(clientSocket, database, service_);
        connection.setSearchIdentity(serverGUID, tcpPort_);
#if PARAS_PROTO_SPVA
        connection.setPeerCredentials(peer);
        connection.setTlsSearchPort(tlsPort());
        if(gate)
        {
            connection.setSessionGate(gate);
            gate->attach(clientSocket);
        }
#endif

        if(!connection.handshake())
        {
            PVA_LOG(LogLevel::WARN,
                    "PVA: connection #%u: handshake failed", number);
        }
        else
        {
            PVA_LOG(LogLevel::DEBUG,
                    "PVA TCP handshake successful");

            while(connection.receiveNextMessage())
            {
            }

            /* One line per closed session, with the reason: this is how a
             * client's "Disconnect" is traced to the client or the board.
             * A client closing its session is the normal end: INFO (shown
             * with iocLogLevel INFO). Anything else is a fault: WARN. The
             * time is the IOC's own uptime (since the first PVA session),
             * not the host's: monotonicMilliseconds() counts from boot.
             * The IOC's start is taken when the server opens its port. */
            const uint64_t nowMs = pva::osal::monotonicMilliseconds();
            const unsigned long ms = static_cast<unsigned long>(nowMs - startMs);
            const unsigned long up = static_cast<unsigned long>((nowMs - serverStartMs()) / 1000U);
            PVA_LOG(connection.closedByPeer() ? LogLevel::INFO : LogLevel::WARN,
                    "PVA: [IOC up %lu s] connection #%u closed after %lu.%03lu s: %s "
                    "(last command 0x%02X)",
                    up, number, ms / 1000UL, ms % 1000UL,
                    connection.closeReason() != nullptr
                        ? connection.closeReason()
                        : "request handler failed",
                    static_cast<unsigned>(connection.lastCommand()));
        }
    }

#if PARAS_PROTO_SPVA
    if(gate)
        gate->detach();
#endif
    clientSocket->close();
    delete clientSocket;

    PVA_LOG(LogLevel::DEBUG,
            "===== PVA TCP Connection Closed =====\n");
}


// ---------------------------------------------------------------------------
// Beacons
//
// A beacon (command 0x00) announces the server so that clients and `pvlist`
// can discover it without searching for a PV. Sent once at start and then
// every PVA_BEACON_PERIOD_MS to each address in EPICS_PVAS_BEACON_ADDR_LIST
// (space separated, default 255.255.255.255) on EPICS_PVAS_BROADCAST_PORT
// (default 5076).
// ---------------------------------------------------------------------------

/**
 * @brief Encode our beacon: GUID, sequence, address ::ffff:0.0.0.0 ("use the
 *        datagram's source"), the TCP port and "tcp".
 *
 * @return false when it did not fit the buffer
 */
bool PVAUDP::buildBeacon(std::vector<uint8_t>& packet)
{
    /* Encoded by PVABeacon, the same class that decodes received beacons. */
    PVABeacon beacon;
    std::memcpy(beacon.guid, serverGUID, sizeof(beacon.guid));
    beacon.flags = 0;
    beacon.beaconSequence = static_cast<uint8_t>(beaconSequence_++);
    beacon.changeCount = 0;
    std::memset(beacon.serverAddress, 0, sizeof(beacon.serverAddress));
    beacon.serverAddress[10] = 0xFF;                       // ::ffff:0.0.0.0 = use source address
    beacon.serverAddress[11] = 0xFF;
    beacon.tcpPort = tcpPort_;
    std::strncpy(beacon.protocol, "tcp", sizeof(beacon.protocol) - 1);

    uint8_t buffer[96];
    BufferWriter out(buffer, sizeof(buffer));
    if(!beacon.serialize(out))
        return false;

    packet.assign(buffer, buffer + out.position());
    return true;
}

/**
 * @brief A beacon every 15 s (PVA_BEACON_PERIOD_MS) to each address of
 *        EPICS_PVAS_BEACON_ADDR_LIST (default the broadcast address), port
 *        EPICS_PVAS_BROADCAST_PORT, so clients notice a restarted server
 *        quickly.
 */
void PVAUDP::beaconLoop()
{
    std::vector<std::string> destinations;
    const char* list = std::getenv("EPICS_PVAS_BEACON_ADDR_LIST");
    std::istringstream addresses(list != nullptr ? list : "255.255.255.255");
    for(std::string address; addresses >> address;)
        destinations.push_back(address);

    uint16_t port = PVA_UDP_PORT;
    if(const char* p = std::getenv("EPICS_PVAS_BROADCAST_PORT"))
    {
        const long value = std::strtol(p, nullptr, 10);
        if(value > 0 && value < 65536)
            port = static_cast<uint16_t>(value);
    }

    if(sockfd != nullptr)
        sockfd->setBroadcastEnabled(true);
    if(!beaconTimer_->start(PVA_BEACON_PERIOD_MS, true))
        return;

    do
    {
        std::vector<uint8_t> packet;
        if(sockfd != nullptr && buildBeacon(packet))
            for(std::size_t i = 0; i < destinations.size(); ++i)
                sockfd->sendTo(packet.data(), packet.size(), destinations[i].c_str(), port);
    }
    while(running_.load() && beaconTimer_->wait());
}


// ---------------------------------------------------------------------------
// Secure PVA (PARAS_PROTO_SPVA)
//
// A second TCP listener whose connections start with a TLS 1.3 handshake;
// after it the PVA session runs exactly as on the plain port, over the
// TlsSocket (PVA/Spva). The handshake runs on the connection's own worker,
// so a slow or hostile client never holds up accept() of the next one.
//
// Certificate status (spec 7, 8.4): a certificate with a status PV is
// watched (PVA/Spva/CertStatusMonitor) unless no_revocation_check.
//   own certificate   TLS is offered once it is GOOD; UNKNOWN pauses every
//                     TLS session and stops offering TLS; BAD closes them
//                     and switches TLS off until a restart.
//   client's          admitted once GOOD; a first status that is not GOOD
//                     drops it (the give-up rule, 7.3.1); later, UNKNOWN
//                     pauses its session and BAD closes it.
// ---------------------------------------------------------------------------
#if PARAS_PROTO_SPVA

namespace {
/** @brief Time a client gets to complete the TLS handshake. */
constexpr int kTlsHandshakeTimeoutMs = 5000;
}

/**
 * @brief Run fn on the admission gate of every TLS session: to close them all,
 *        or to tell them the server's own certificate status changed.
 */
void PVAUDP::forEachGate(const std::function<void(paras::spva::SessionGate&)>& fn)
{
    if(gatesMutex_ == nullptr)
        return;
    std::vector<std::shared_ptr<paras::spva::SessionGate> > live;
    {
        pva::osal::LockGuard lock(*gatesMutex_);
        for(std::size_t i = 0; i < gates_.size();)
        {
            if(std::shared_ptr<paras::spva::SessionGate> g = gates_[i].lock())
            {
                live.push_back(g);
                ++i;
            }
            else
            {
                gates_[i] = gates_.back();
                gates_.pop_back();
            }
        }
    }
    for(std::size_t i = 0; i < live.size(); ++i)
        fn(*live[i]);
}

/**
 * @brief Secure PVA: this server's own certificate status changed
 *        (CertStatusMonitor).
 *
 * BAD (revoked, expired) is final: TLS is switched off and the TLS sessions are
 * closed. GOOD offers TLS in searches and lets paused sessions run; any other
 * status stops offering TLS and pauses the TLS sessions until it is GOOD again.
 * Without certificate status in the build it does nothing.
 */
void PVAUDP::onOwnStatus(const paras::spva::StatusReport& report)
{
#if !PARAS_SPVA_STATUS
    (void)report;          // no certificate status in this build
}
#else
    using paras::spva::StatusClass;
    if(report.cls == StatusClass::Bad)
    {
        if(!tlsDegraded_.exchange(true))
            PVA_LOG(LogLevel::WARN,
                    "SPVA: this server's certificate is %s: TLS switched off and its sessions "
                    "closed; a new certificate and a restart are needed\n",
                    report.describe().c_str());
        tlsReady_ = false;
        ownGood_ = false;
        forEachGate([](paras::spva::SessionGate& g) { g.close(); });
        return;
    }
    if(tlsDegraded_.load())
        return;                                  // BAD is final
    const bool good = report.cls == StatusClass::Good;
    if(good != tlsReady_.load())
        PVA_LOG(LogLevel::WARN, good
                ? "SPVA: this server's certificate is GOOD: TLS offered\n"
                : "SPVA: this server's certificate status is not GOOD: TLS not offered, "
                  "TLS sessions paused\n");
    ownGood_ = good;
    tlsReady_ = good;
    forEachGate([good](paras::spva::SessionGate& g) { g.setOwnGood(good); });
}
#endif

/**
 * @brief Secure PVA: load the identity and open the TLS port.
 *
 * A new client waits at most PARAS_SPVA_ADMISSION_WAIT_MS (default 20 s) for
 * its certificate's first status. The identity and policy are logged once.
 */
bool PVAUDP::openTLS()
{
    if(tlsListenSocket_ != nullptr)
        return true;

    const paras::spva::TlsServerConfig config = paras::spva::readTlsServerConfig();
    for(std::size_t i = 0; i < config.warnings.size(); ++i)
        PVA_LOG(LogLevel::WARN, "SPVA: %s", config.warnings[i].c_str());
    if(!config.enabled())
    {
        PVA_LOG(LogLevel::INFO, "SPVA: off (EPICS_PVAS_TLS_KEYCHAIN not set)");
        return true;
    }

    std::string error;
    tls_ = paras::spva::TlsContext::create(config, error);
    if(tls_ == nullptr)
    {
        PVA_LOG(LogLevel::ERROR, "SPVA: TLS not started: %s", error.c_str());
        if(config.stopIfNoCert)
            PVA_LOG(LogLevel::ERROR, "SPVA: EPICS_PVAS_TLS_STOP_IF_NO_CERT=YES: server not started");
        return !config.stopIfNoCert;
    }

    tlsListenSocket_ = pva::osal::listenTcp(config.port, 16, tlsPort_);
    if(tlsListenSocket_ == nullptr)
    {
        PVA_LOG(LogLevel::ERROR, "SPVA: cannot listen for TLS on port %u",
                (unsigned)config.port);
        delete tls_;
        tls_ = nullptr;
        return !config.stopIfNoCert;
    }
    if(tlsPort_ != config.port)
        PVA_LOG(LogLevel::WARN,
                "SPVA: TLS port %u is in use (another IOC?); serving TLS on port %u",
                (unsigned)config.port, (unsigned)tlsPort_);

    gatesMutex_ = pva::osal::createMutex();
    /* Time a new client waits for the first status of its certificate
     * (default 20 s). The spec sets no limit; this one keeps a server from
     * collecting connections while the status service is unreachable. */
    if(const char* wait = std::getenv("PARAS_SPVA_ADMISSION_WAIT_MS"))
        if(std::atoi(wait) > 0)
            admissionWaitMs_ = std::atoi(wait);
#if PARAS_SPVA_STATUS
    if(!config.noRevocationCheck)
        statusMonitor_ = new paras::spva::CertStatusMonitor(tls_->trustStore());
#endif

    PARASRegistry::instance().add("protocol-server", "spva", this);
    /* Once per start, at the default level: which identity this server
     * presents and its policy. */
    PVA_LOG(LogLevel::WARN,
            "SPVA: TLS on port %u as %s (certificate %s), client certificate %s%s",
            (unsigned)tlsPort_, tls_->identity().c_str(), tls_->certId().c_str(),
            config.requireClientCert ? "required" : "optional",
            config.noRevocationCheck ? ", no revocation check" : "");

#if !PARAS_SPVA_STATUS
    /* Mbed TLS build (the boards): no certificate-status client. The gateway
     * in front checks operators' certificates; see docs/SPVA.md. */
    if(!tls_->statusPv().empty())
        PVA_LOG(LogLevel::WARN, "SPVA: certificate status not checked by this build "
                "(this server's status PV %s is not watched)", tls_->statusPv().c_str());
    tlsReady_ = true;
#else
    if(statusMonitor_ && !tls_->statusPv().empty())
    {
        /* Local-cert gate (spec 7.3.1): TLS is offered once this server's
         * own certificate is GOOD. */
        tlsReady_ = false;
        PVA_LOG(LogLevel::WARN, "SPVA: TLS offered once the status of this server's certificate "
                "(%s) is GOOD\n", tls_->statusPv().c_str());
        ownWatch_ = statusMonitor_->watch(tls_->statusPv(), tls_->certificate(), tls_->issuer(),
            [this](const paras::spva::StatusReport& r) { onOwnStatus(r); });
        if(!ownWatch_)
            PVA_LOG(LogLevel::ERROR, "SPVA: cannot watch %s: TLS stays off\n",
                    tls_->statusPv().c_str());
    }
    else
        tlsReady_ = true;
#endif
    return true;
}

/**
 * @brief Accept TLS clients.
 *
 * While this server's own certificate is not GOOD no TLS is offered. The
 * session object is created here and the handshake runs on the client's own
 * task.
 */
void PVAUDP::acceptTLS()
{
    if(tlsListenSocket_ == nullptr || tls_ == nullptr)
        return;
    pva::osal::ITcpSocket* clientSocket = tlsListenSocket_->accept();
    if(clientSocket == nullptr)
        return;                            // bounded wait expired, or an error (logged)

    if(!tlsReady_.load())
    {
        /* Own certificate not GOOD: TLS is not offered. */
        PVA_LOG(LogLevel::INFO, "SPVA: TLS connection refused: this server's certificate "
                "status is not GOOD\n");
        clientSocket->close();
        delete clientSocket;
        return;
    }

    /* The TLS session is made here, on the accept task: the worker then
     * needs nothing from tls_ (close() deletes it after joining this task,
     * while sessions may still be running). */
    paras::spva::TlsSocket* tls = tls_->wrap(clientSocket);
    if(tls == nullptr)
    {
        PVA_LOG(LogLevel::ERROR, "SPVA: no TLS session for a new client (out of memory?)");
        clientSocket->close();
        delete clientSocket;
        return;
    }
    const bool noRevocationCheck = tls_->config().noRevocationCheck;

    pva::osal::ITask* task = pva::osal::createTask(
        [this, tls, noRevocationCheck]() { this->serviceTlsConnection(tls, noRevocationCheck); },
        "PVATlsClient", 0, pva::osal::kPriorityNetwork);
    if(task != nullptr && task->startDetached())
    {
        delete task;
        return;
    }
    delete task;
    tls->close();
    delete tls;
}

/**
 * @brief One TLS client: handshake, then the certificate gate (spec 7.3): the
 *        client is admitted once its certificate status is GOOD, and refused
 *        (logged at WARN with the reason) when the status cannot be watched, is
 *        not GOOD, or does not arrive in time; then the same session as TCP.
 */
void PVAUDP::serviceTlsConnection(paras::spva::TlsSocket* tls, bool noRevocationCheck)
{
    using paras::spva::StatusClass;
    char address[64] = "?";
    tls->peerAddress(address, sizeof(address));

    std::string error;
    if(!tls->acceptHandshake(kTlsHandshakeTimeoutMs, error))
    {
        PVA_LOG(LogLevel::WARN, "SPVA: TLS handshake with %s failed: %s", address, error.c_str());
        tls->close();
        delete tls;
        return;
    }

    tls->credentials().peer = address;
    const paras::spva::PeerCredentials peer = tls->credentials();
    PVA_LOG(LogLevel::INFO, "SPVA: %s connected over %s, %s%s", address,
            tls->sessionDescription().c_str(),
            peer.hasCertificate ? "client certificate " : "no client certificate",
            peer.subject.c_str());

    std::shared_ptr<paras::spva::SessionGate> gate = std::make_shared<paras::spva::SessionGate>();
    gate->setOwnGood(ownGood_.load());

    /* Server peer-cert gate (spec 7.3, 7.3.1). */
    std::shared_ptr<paras::spva::CertStatusMonitor::Watch> peerWatch;
#if !PARAS_SPVA_STATUS
    if(peer.hasCertificate && !peer.statusPv.empty() && !noRevocationCheck)
        PVA_LOG(LogLevel::INFO, "SPVA: %s: status of %s not checked by this build", address,
                peer.subject.c_str());
#else
    if(peer.hasCertificate && !peer.statusPv.empty() && !noRevocationCheck && statusMonitor_)
    {
        gate->setPeerGood(false);
        std::weak_ptr<paras::spva::SessionGate> weakGate = gate;
        const std::string who = peer.subject + " from " + peer.peer;
        peerWatch = statusMonitor_->watch(peer.statusPv, tls->peerCertificate(), tls->peerIssuer(),
            [weakGate, who](const paras::spva::StatusReport& r)
            {
                std::shared_ptr<paras::spva::SessionGate> g = weakGate.lock();
                if(!g)
                    return;
                if(r.cls == StatusClass::Bad)
                {
                    /* Before admission the admission loop reports it. */
                    if(g->running())
                        PVA_LOG(LogLevel::WARN, "SPVA: closing the session of %s: certificate %s\n",
                                who.c_str(), r.describe().c_str());
                    g->close();
                }
                else
                    g->setPeerGood(r.cls == StatusClass::Good);
            });

        const uint64_t deadline = pva::osal::monotonicMilliseconds() + admissionWaitMs_;
        const char* refusal = nullptr;
        paras::spva::StatusReport r;
        for(;;)
        {
            r = peerWatch ? peerWatch->report() : paras::spva::StatusReport();
            if(!peerWatch)
            {
                refusal = "cannot watch its certificate status";
                break;
            }
            if(r.received && r.cls == StatusClass::Good)
                break;
            if(r.received && r.authoritative)
            {
                refusal = "give-up: its certificate status is not GOOD";
                break;
            }
            if(gate->closed() || tlsDegraded_.load())
            {
                refusal = "TLS switched off";
                break;
            }
            if(pva::osal::monotonicMilliseconds() >= deadline)
            {
                refusal = "no certificate status in time (is PVACMS reachable? "
                          "EPICS_PVA_ADDR_LIST)";
                break;
            }
            pva::osal::sleepMilliseconds(50);
        }
        if(refusal != nullptr)
        {
            PVA_LOG(LogLevel::WARN, "SPVA: %s refused, %s: %s %s\n", address, refusal,
                    peer.subject.c_str(), r.received ? r.describe().c_str() : peer.statusPv.c_str());
            tls->close();
            delete tls;
            return;
        }
        gate->setPeerGood(true);
    }
#endif

    if(gatesMutex_ != nullptr)
    {
        pva::osal::LockGuard lock(*gatesMutex_);
        gates_.push_back(gate);
    }
    serviceSession(tls, peer, gate);
}

#endif // PARAS_PROTO_SPVA
