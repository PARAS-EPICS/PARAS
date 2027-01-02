/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_CA_SERVER_H
#define PARAS_CA_SERVER_H

/**
 * @file CAServer.h
 * @brief Channel Access server (CA protocol 4.13, as served by EPICS Base
 *        RSRV).
 *
 *   UDP task     answers name searches on the server port (5064) and sends
 *                beacons (CA_PROTO_RSRV_IS_UP) to the beacon port (5065):
 *                20 ms after start, doubling up to 15 s
 *   accept task  takes TCP connections on the server port; each becomes a
 *                circuit with two tasks:
 *     receive    frames requests and answers them: channels, get, put,
 *                put-notify, monitors, echo, clear
 *     event      sends monitor updates
 *
 * Monitor updates come from onRecordUpdate(), registered with
 * paras::MonitorFanout, with the event mask PARASIOC raised (DBE_VALUE past
 * MDEL, DBE_LOG past ADEL, DBE_ALARM). A subscription is sent an update only
 * when that mask meets its own, as with an EPICS IOC. onRecordUpdate() only
 * marks subscriptions pending and wakes the circuit's event task, which reads
 * the record's current state when it
 * sends, so a slow client gets the latest value rather than a backlog, and
 * record processing never waits for the network (as in RSRV).
 *
 * Records are read and written only through CARecordView (record lock,
 * IProcessVariable::put).
 */

#include "CARecordView.h"

#include "OSALAtomic.h"
#include <functional>
#include <cstdint>
#include <string>
#include <vector>

class PVDatabase;
class PARASIOC;

namespace pva { namespace osal {
class IMutex; class ITask; class ITcpSocket; class IUdpSocket;
} }

/* Build-time sizing (paras_config.h or the compiler command line).
 * Memory per circuit: two tasks of PARAS_CA_TASK_STACK_BYTES, plus buffers
 * that grow with the largest payload sent. */
#ifndef PARAS_CA_TASK_STACK_BYTES
#define PARAS_CA_TASK_STACK_BYTES 16384u
#endif
#ifndef PARAS_CA_MAX_CIRCUITS
#define PARAS_CA_MAX_CIRCUITS 16u
#endif
#ifndef PARAS_CA_MAX_ARRAY_BYTES
#define PARAS_CA_MAX_ARRAY_BYTES 262144u
#endif

namespace paras {
namespace ca {

class CACircuit;

/**
 * @brief The CA server's settings: ports, beacon destinations, the connection
 *        limit and the largest array.
 */
struct CAServerConfig
{
    /** @brief UDP search port and TCP listen port (EPICS_CA_SERVER_PORT). */
    uint16_t serverPort;
    /** @brief Beacon destination port (EPICS_CA_REPEATER_PORT). */
    uint16_t beaconPort;
    /**
     * @brief Beacon destinations (EPICS_CAS_BEACON_ADDR_LIST); empty = none.
     */
    std::vector<std::string> beaconAddresses;
    /**
     * @brief Most concurrent client circuits; more connections are refused.
     */
    unsigned maxCircuits;
    /** @brief Largest payload accepted or sent (EPICS_CA_MAX_ARRAY_BYTES). */
    uint32_t maxArrayBytes;

    /**
     * @brief The EPICS defaults: port 5064, repeater port 5065, beacons to
     *        255.255.255.255.
     */
    CAServerConfig()
        : serverPort(kServerPort), beaconPort(kRepeaterPort),
          beaconAddresses(1, "255.255.255.255"),
          maxCircuits(PARAS_CA_MAX_CIRCUITS), maxArrayBytes(PARAS_CA_MAX_ARRAY_BYTES)
    {
    }
};

/**
 * @brief The Channel Access server: searches and beacons over UDP, one circuit
 *        per client over TCP, the records seen through CARecordView.
 */
class CAServer
{
public:
    CAServer(PVDatabase& database, PARASIOC& ioc,
             const CAServerConfig& config = CAServerConfig());
    ~CAServer();

    /**
     * @brief Open the sockets and start the tasks.
     *
     * False if a socket cannot be opened (port in use, ...); nothing is left
     * running then.
     */
    bool start();
    /**
     * @brief Close every circuit and stop all tasks.
     *
     * Safe to call twice. On FreeRTOS the OSAL's accept() and UDP receive block
     * forever, so the server cannot be stopped: stop() only logs a warning, and
     * the server runs for the IOC's lifetime (as the PVA server does there).
     */
    void stop();

    /**
     * @brief MonitorFanout listener: record `name` raised `eventMask` (DBE_*).
     *
     * Never blocks.
     */
    void onRecordUpdate(const std::string& name, uint16_t eventMask);



    unsigned circuitCount() const;

    /**
     * @brief Diagnostics (IOC shell: casr, catrace; see CA/CAShell.h).
     *        report(): server state and one line per client circuit; level >= 1
     *        adds each circuit's channels and subscriptions (EPICS casr).
     */
    std::string report(int level) const;
    /**
     * @brief Log searches, connections and channel creations with a time stamp
     *        (millisecond resolution), to see where a slow connect spends its
     *        time.
     */
    void setTrace(bool on) { trace_.store(on); }
    /** @brief True when requests are traced to the log (setTrace()). */
    bool tracing() const { return trace_.load(); }
    void trace(const char* format, ...) const
#if defined(__GNUC__)
        __attribute__((format(printf, 2, 3)))
#endif
        ;
    /** @brief The record view the circuits use. */
    const CARecordView& view() const { return view_; }
    /** @brief The settings the server was made with. */
    const CAServerConfig& config() const { return config_; }
    /**
     * @brief The TCP port served: config().serverPort, or the free port taken
     *        when that one is in use (announced in search replies and beacons).
     */
    uint16_t tcpPort() const { return tcpPort_; }

private:
    CAServer(const CAServer&);
    CAServer& operator=(const CAServer&);

    void udpLoop();
    void beaconLoop();
    void acceptLoop();
    void handleDatagram(const uint8_t* data, std::size_t len,
                        const char* address, uint16_t port);
    void reapCircuits(bool all);
    void sendUdp(const uint8_t* data, std::size_t len, const char* address, uint16_t port);

    CARecordView   view_;
    CAServerConfig config_;

    pva::osal::Atomic<bool> running_;
    pva::osal::Atomic<bool> trace_;
    uint16_t tcpPort_;
    pva::osal::IUdpSocket* udp_;
    pva::osal::ITcpSocket* listener_;
    pva::osal::ITask* udpTask_;
    pva::osal::ITask* beaconTask_;
    pva::osal::ITask* acceptTask_;
    pva::osal::IMutex* udpSendMutex_;

    mutable pva::osal::IMutex* circuitsMutex_;
    std::vector<CACircuit*> circuits_;
};

} // namespace ca
} // namespace paras

#endif
