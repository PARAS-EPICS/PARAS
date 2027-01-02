/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file OSALSocket.h
 * @brief OSAL sockets: TCP and UDP sockets with one API on every OS.
 */
#ifndef PVA_OSAL_SOCKET_H
#define PVA_OSAL_SOCKET_H
#include "OSALConfig.h"
#include <cstddef>
#include <cstdint>

namespace pva {
namespace osal {

/**
 * @brief TCP and UDP sockets with one API on every OS.
 *
 * The IOC's protocol servers and clients (CA, PVA, Modbus, StreamDevice, the
 * archiver's database clients) all use these, which is what lets them run on
 * the RTOS ports unchanged.
 */
class ITcpSocket
{
public:
    /** @brief Closes the socket if still open. */
    virtual ~ITcpSocket() = default;

    /**
     * @brief Server side: bind to `port` on every interface (0: any free port)
     *        and listen, with up to `backlog` connections waiting.
     *
     * @return false when the port cannot be bound
     */
    virtual bool listen(uint16_t port, int backlog = 8) = 0;
    /**
     * @brief The local port of a bound socket (after listen(0), the one the OS
     *        chose); 0 where the OS layer cannot tell.
     */
    virtual uint16_t localPort() const { return 0; }
    /**
     * @brief Client side: connect to `address` (IPv4 dotted or host name) and
     *        `port`, giving up after `timeoutMs`.
     *
     * False if not supported on this OS yet (the default) or if the connection
     * fails.
     */
    virtual bool connect(const char* address, uint16_t port, int timeoutMs)
    {
        (void)address; (void)port; (void)timeoutMs;
        return false;
    }
    /**
     * @brief Wait for the next client connection.
     *
     * @return a new socket for it (the caller deletes it), or null on error or shutdown
     */
    virtual ITcpSocket* accept() = 0;

    /**
     * @brief Send up to `size` bytes.
     *
     * @return the number sent (may be less than size), or -1 on error or send timeout
     */
    virtual int send(const uint8_t* data, std::size_t size) = 0;
    /**
     * @brief Receive up to `size` bytes, waiting up to the receive timeout.
     *
     * @return bytes received, 0 when the peer closed the connection, -1 on error or timeout (errno EAGAIN/EWOULDBLOCK for a timeout)
     */
    virtual int receive(uint8_t* data, std::size_t size) = 0;
    /** @brief How long receive() waits, in seconds (0: forever). */
    virtual void setReceiveTimeoutSeconds(int seconds) = 0;
    /**
     * @brief Receive with a timeout in milliseconds, with one meaning on every OS:
     *   > 0  bytes received
     *     0  nothing arrived within timeoutMs (the connection is still up)
     *    -1  the peer closed the connection, or it failed
     * timeoutMs 0 only takes what has already arrived. Used by message-based
     * device support (StreamDevice), where "no reply yet" and "connection
     * lost" lead to different alarms. The default (an OS without it): -1.
     */
    virtual int receiveFor(uint8_t* data, std::size_t size, int timeoutMs)
    {
        (void)data; (void)size; (void)timeoutMs;
        return -1;
    }
    /**
     * @brief Bounds a blocking send so a stalled peer cannot hold delivery
     *        forever.
     */
    virtual void setSendTimeoutMilliseconds(int milliseconds) = 0;

    /**
     * @brief Numeric address of the connected peer ("10.0.0.5") into `text`.
     *
     * False where the OS layer cannot tell (the default). Used for logs and for
     * access control (Secure PVA peer credentials).
     */
    virtual bool peerAddress(char* text, std::size_t size) const
    {
        (void)text; (void)size;
        return false;
    }

    /**
     * @brief Disable further sends and receives without releasing the
     *        descriptor.
     *
     * Unlike close(), this is safe to call from a thread other than the one
     * that owns the socket: a receive blocked in another thread returns
     * promptly with an error, and the descriptor cannot be reused by the OS
     * until the owner calls close().
     */
    virtual void shutdown() = 0;

    /**
     * @brief Release the socket.
     *
     * Only the owning thread may call this.
     */
    virtual void close() = 0;
};

/**
 * @brief A new TCP socket; `fd` wraps an existing descriptor where the OS has
 *        them (-1: none).
 *
 * The caller deletes it.
 */
ITcpSocket* createTcpSocket(int fd = -1);

/**
 * @brief Listen on `port`; if it is taken (another IOC on this host), listen on
 *        a port the OS chooses instead, as EPICS rsrv and pvxs do, and report
 *        it in `actualPort` so search replies and beacons can announce it.
 *
 * Null when neither works (or the OS layer cannot report the chosen port).
 */
inline ITcpSocket* listenTcp(uint16_t port, int backlog, uint16_t& actualPort)
{
    ITcpSocket* s = createTcpSocket();
    if(s != 0 && s->listen(port, backlog))
    {
        actualPort = port;
        return s;
    }
    delete s;
    if(port == 0)
        return 0;
    s = createTcpSocket();
    if(s != 0 && s->listen(0, backlog))
    {
        actualPort = s->localPort();
        if(actualPort != 0)
            return s;
    }
    delete s;
    return 0;
}

/**
 * @brief A UDP socket with one API on every OS (PVA and CA searches and
 *        beacons).
 */
class IUdpSocket
{
public:
    /** @brief Closes the socket if still open. */
    virtual ~IUdpSocket() = default;

    /**
     * @brief Create the socket and bind it to `port` on every interface, shared
     *        with other programs on the host (SO_REUSEADDR where the OS has
     *        it).
     *
     * @return false when it cannot be bound
     */
    virtual bool bind(uint16_t port) = 0;
    /** @brief Allow sending to broadcast addresses. */
    virtual bool setBroadcastEnabled(bool enabled) = 0;

    /**
     * @brief Send one datagram to `address` (IPv4 dotted) and `port`.
     *
     * @return bytes sent, or -1 on error
     */
    virtual int sendTo(
        const uint8_t* data,
        std::size_t size,
        const char* address,
        uint16_t port) = 0;

    /**
     * @brief Wait for one datagram; its sender's address (dotted) and port are
     *        returned too.
     *
     * @return bytes received, or 0 or less on timeout or error
     */
    virtual int receiveFrom(
        uint8_t* data,
        std::size_t size,
        char* address,
        std::size_t addressSize,
        uint16_t& port) = 0;

    /**
     * @brief Timeout of receiveFrom() in milliseconds; call after bind().
     *
     * On a timeout receiveFrom() returns 0 or a negative value. False where the
     * platform cannot set one: receiveFrom() then blocks (or keeps its own
     * default), so a caller that needs a timeout must not rely on it.
     */
    virtual bool setReceiveTimeoutMilliseconds(int milliseconds)
    {
        (void)milliseconds;
        return false;
    }

    /** @brief Close the socket (only from the task that owns it). */
    virtual void close() = 0;
};

/**
 * @brief A new, unbound UDP socket.
 *
 * The caller deletes it.
 */
IUdpSocket* createUdpSocket();

/**
 * @brief This host's name, for protocols that send it (CA HOST_NAME).
 *
 * Writes a NUL-terminated name into buf (size > 0) and returns true; on a
 * system without a host name: $EPICS_HOSTNAME, else a fixed "paras-\<os>".
 */
bool hostName(char* buf, std::size_t size);

} // namespace osal
} // namespace pva

#endif // PVA_OSAL_SOCKET_H
