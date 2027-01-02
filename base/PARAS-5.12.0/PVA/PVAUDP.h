/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file PVAUDP.h
 * @brief The pvAccess UDP side: name searches (clients broadcast "who has X?",
 *        default port 5076) and beacons (the server announces itself, so
 *        clients reconnect quickly after a restart).
 * @date Aug 6, 2026
 * @author radhika
 */

#ifndef PVAUDP_H_
#define PVAUDP_H_


#include <stdint.h>
#include "OSALAtomic.h"
#include <vector>
#include <string>

#include "PVAStructures.h"
#include "BufferReader.h"
#include "PVABeacon.h"
#include "PVASearchResponse.h"
#include "PVASearchRequest.h"
#include "PVAConnection.h"
#include "PVDatabase.h"
#include "OSAL/OSALSocket.h"
#include "OSAL/OSALTask.h"
#include "OSAL/OSALTimerEvent.h"
#include "Spva/PeerCredentials.h"
#include "Spva/SessionGate.h"
#include "Spva/CertStatusMonitor.h"
#include <memory>
#include <vector>

namespace paras { namespace spva { class TlsContext; class TlsSocket; } }
/**
 * @brief PVA discovery and TCP-listener service.
 *
 * UDP search/beacon handling lives here; each accepted TCP client is handed to
 * serviceConnection() on its own OSAL worker so slow clients do not serialize
 * the accept loop.
 */
class PVAUDP
{
public:

    PVAUDP(PVDatabase& db,IProcessVariable& service);
    ~PVAUDP();

    bool open(uint16_t port = 5076);

    void close();

    void run();

    bool sendSearch(const std::string& pvName);

    bool openTCP(uint16_t port);
    /**
     * @brief The TCP port served: the one asked for, or a free one if it was
     *        taken.
     */
    uint16_t tcpPort() const { return tcpPort_; }
    void acceptTCP();

    /**
     * @brief Secure PVA (PARAS_PROTO_SPVA, Linux): when EPICS_PVAS_TLS_KEYCHAIN
     *        is set, a second listener for TLS connections
     *        (EPICS_PVAS_TLS_PORT, default 5076), answered in searches that ask
     *        for "tls".
     *
     * Called by openTCP(). False only when TLS is configured, cannot be set up,
     * and EPICS_PVAS_TLS_STOP_IF_NO_CERT=YES; otherwise TLS is left off with an
     * error and plain PVA is served.
     */
    bool openTLS();            ///< Secure PVA builds only
    /**
     * @brief The TLS port served, when TLS is ready: on, and this server's own
     *        certificate status GOOD (0: TLS off or not ready; always 0 without
     *        Secure PVA).
     *
     * Searches answer "tls" only then.
     */
    uint16_t tlsPort() const
    {
        return tlsListenSocket_ != nullptr && tlsReady_.load() ? tlsPort_ : 0;
    }
    void acceptTLS();          ///< Secure PVA builds only

protected:

    virtual void onBeacon(const uint8_t* packet,
                          size_t length,
                          const char* ip);

    virtual void onSearchResponse(const uint8_t* packet,
                                  size_t length,
                                  const char* ip);
    virtual void  onSearchRequest(const uint8_t* packet,
            size_t length,
            const char* ip,uint16_t sourcePort);

private:
    /** @brief Beacon task: sends a beacon at start and then periodically. */
    void beaconLoop();
    bool buildBeacon(std::vector<uint8_t>& packet);

    pva::osal::Atomic<bool> running_;
    pva::osal::ITask* beaconTask_ = nullptr;
    pva::osal::ITimerEvent* beaconTimer_ = nullptr;
    unsigned int beaconSequence_ = 0;
    uint16_t tcpPort_ = 5075;
    pva::osal::ITask* udpTask;
    pva::osal::ITask* tcpTask;
    pva::osal::IUdpSocket* sockfd;
    uint16_t localPort;
    uint8_t serverGUID[12];
    pva::osal::ITcpSocket* tcpListenSocket;
    PVDatabase& database;
    IProcessVariable& service_;
    bool receivePacket();

    bool parseHeader(const uint8_t* packet,
                     size_t len,
                     uint8_t& cmd);

    /**
     * @brief Runs the full per-connection lifecycle (handshake, then the
     *        receiveNextMessage() loop, then close) for one already- accept()ed
     *        client socket. acceptTCP() hands each new connection off to its
     *        own thread running this, so that one slow/idle client (e.g.
     *        sitting in the Echo/responsiveness wait in PVAConnection) can
     *        never block accept() of the next client -- see "make this support
     *        multiple clients simultaneously".
     */
    void serviceConnection(pva::osal::ITcpSocket* clientSocket);

    /**
     * @brief The PVA session on a connected socket (plain or TLS); closes and
     *        deletes it.
     *
     * `peer`: what the transport knows about the client.
     */
    void serviceSession(pva::osal::ITcpSocket* clientSocket,
                        const paras::spva::PeerCredentials& peer,
                        const std::shared_ptr<paras::spva::SessionGate>& gate =
                            std::shared_ptr<paras::spva::SessionGate>());

    /**
     * @brief Secure PVA builds: TLS handshake on an accepted connection, then
     *        serviceSession().
     *
     * The members below exist in every build (null / 0 without Secure PVA) so
     * the class layout never depends on the configuration.
     */
    void serviceTlsConnection(paras::spva::TlsSocket* tls, bool noRevocationCheck);

    paras::spva::TlsContext* tls_ = nullptr;
    pva::osal::ITcpSocket* tlsListenSocket_ = nullptr;
    pva::osal::ITask* tlsTask_ = nullptr;
    uint16_t tlsPort_ = 0;

    /* Certificate status (Secure PVA builds). tlsReady_: own certificate
     * GOOD (or not monitored); tlsDegraded_: own certificate REVOKED or
     * EXPIRED, TLS stays off until a restart with a new certificate. */
    /**
     * @brief Raw pointer: only Secure PVA builds create and delete it, so other
     *        builds need no CertStatusMonitor code at all.
     */
    paras::spva::CertStatusMonitor* statusMonitor_ = nullptr;
    std::shared_ptr<paras::spva::CertStatusMonitor::Watch> ownWatch_;
    pva::osal::Atomic<bool> tlsReady_{false};
    pva::osal::Atomic<bool> tlsDegraded_{false};
    pva::osal::Atomic<bool> ownGood_{true};
    pva::osal::IMutex* gatesMutex_ = nullptr;
    int admissionWaitMs_ = 20000;
    std::vector<std::weak_ptr<paras::spva::SessionGate> > gates_;

    void onOwnStatus(const paras::spva::StatusReport& report);
    void forEachGate(const std::function<void(paras::spva::SessionGate&)>& fn);

};




#endif /* PVAUDP_H_ */
