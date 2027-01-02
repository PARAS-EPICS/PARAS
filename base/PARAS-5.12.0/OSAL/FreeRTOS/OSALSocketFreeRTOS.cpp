// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file OSALSocketFreeRTOS.cpp
 * @brief TCP and UDP sockets (OSALSocket.h) for the PVA and CA servers: listen,
 *        accept, connect, send and receive with timeouts, UDP broadcast for
 *        searches and beacons.
 *
 * FreeRTOS: the FreeRTOS+TCP API (FreeRTOS_socket, _recv ...).
 */
#include <cerrno>
#include "OSALSocket.h"

#include "FreeRTOS.h"
#include "FreeRTOS_Sockets.h"
#include "FreeRTOS_IP.h"

#include <cstdio>
#include "../../PVA/PVALog.h"
#include <cstdlib>
#include <cstring>

#ifndef configPVA_TX_WINDOW_SIZE
#define configPVA_TX_WINDOW_SIZE    2
#endif

#ifndef configPVA_RX_WINDOW_SIZE
#define configPVA_RX_WINDOW_SIZE    2
#endif


#ifndef PARAS_FREERTOS_UDP_BIND_ADDRESS
#define PARAS_FREERTOS_UDP_BIND_ADDRESS "10.0.2.15"
#endif

/* Bounded sends are mandatory (see setSendTimeoutMilliseconds()). */
#ifndef FREERTOS_SO_SNDTIMEO
#error "PARAS requires FREERTOS_SO_SNDTIMEO (bounded TCP send) from FreeRTOS+TCP"
#endif

namespace pva
{
namespace osal
{

/* ========================================================================
 * FreeRTOS TCP Socket
 * ======================================================================== */

/** @brief ITcpSocket on FreeRTOS+TCP. */
class FreeRTOSTcpSocket final : public ITcpSocket
{
public:

    explicit FreeRTOSTcpSocket(
        Socket_t socket = FREERTOS_INVALID_SOCKET)
        : socket_(socket)
    {
    }


    /** @brief Closes the socket. */
    ~FreeRTOSTcpSocket() override
    {
        close();
    }


    bool listen(
        uint16_t port,
        int backlog) override
    {
        /*
         * Create the socket only for a listening socket.
         *
         * An accepted socket is constructed with the Socket_t returned
         * by FreeRTOS_accept().
         */
        if(socket_ == FREERTOS_INVALID_SOCKET)
        {
            socket_ = FreeRTOS_socket(
                FREERTOS_AF_INET,
                FREERTOS_SOCK_STREAM,
                FREERTOS_IPPROTO_TCP);

            if(socket_ == FREERTOS_INVALID_SOCKET)
            {
                return false;
            }
        }


        /*
         * Match the working FreeRTOS POSIX TCP server.
         *
         * accept() must block waiting for an incoming connection.
         */
        const TickType_t receiveTimeout = portMAX_DELAY;

        if(FreeRTOS_setsockopt(
                socket_,
                0,
                FREERTOS_SO_RCVTIMEO,
                &receiveTimeout,
                sizeof(receiveTimeout)) != 0)
        {
            close();
            return false;
        }


#if ( ipconfigUSE_TCP_WIN == 1 )

        /*
         * TCP buffer/window configuration.
         *
         * The FreeRTOS POSIX echo server uses window multiplier 2.
         */
        WinProperties_t winProps;

        winProps.lTxBufSize =
            ipconfigTCP_TX_BUFFER_LENGTH;

        winProps.lTxWinSize =
            configPVA_TX_WINDOW_SIZE;

        winProps.lRxBufSize =
            ipconfigTCP_RX_BUFFER_LENGTH;

        winProps.lRxWinSize =
            configPVA_RX_WINDOW_SIZE;

        if(FreeRTOS_setsockopt(
                socket_,
                0,
                FREERTOS_SO_WIN_PROPERTIES,
                &winProps,
                sizeof(winProps)) != 0)
        {
            close();
            return false;
        }

#endif


        /*
         * Bind to all local IPv4 addresses.
         */
        freertos_sockaddr address;

        std::memset(
            &address,
            0,
            sizeof(address));

        address.sin_family =
            FREERTOS_AF_INET;

        address.sin_port =
            FreeRTOS_htons(port);

        address.sin_address.ulIP_IPv4 = 0;


        if(FreeRTOS_bind(
                socket_,
                &address,
                sizeof(address)) < 0)
        {
            close();
            return false;
        }


        /*
         * Start listening.
         */
        if(FreeRTOS_listen(
                socket_,
                backlog) != 0)
        {
            close();
            return false;
        }


        return true;
    }


    ITcpSocket* accept() override
    {
        freertos_sockaddr clientAddress;

        std::memset(
            &clientAddress,
            0,
            sizeof(clientAddress));

        socklen_t addressLength =
            sizeof(clientAddress);


        /*
         * FreeRTOS_accept() returns the actual connected Socket_t.
         */
        Socket_t client =
            FreeRTOS_accept(
                socket_,
                &clientAddress,
                &addressLength);


        if(client == FREERTOS_INVALID_SOCKET ||
           client == nullptr)
        {
            return nullptr;
        }


        /*
         * IMPORTANT:
         *
         * Preserve the Socket_t returned by accept().
         * Do not create an empty socket wrapper here.
         */
        return new FreeRTOSTcpSocket(client);
    }


    /**
     * @brief Client side (OSALSocket.h): connect to an IPv4 dotted address
     *        within timeoutMs.
     *
     * Used by device support that talks to a TCP server, e.g. the LLRF network
     * driver (Demo/LLRFController/LLRFNetDriver.cpp) and StreamDevice-style
     * instruments.
     *
     * FreeRTOS_connect() blocks for at most the socket's receive timeout,
     * so that bounds the attempt. Afterwards the receive timeout is
     * "wait forever", as for an accepted socket; callers that need a bound
     * use receiveFor() or setReceiveTimeoutSeconds().
     */
    bool connect(const char* address,
                 uint16_t port,
                 int timeoutMs) override
    {
        if(address == nullptr || port == 0)
            return false;

        const uint32_t ip = FreeRTOS_inet_addr(address);
        if(ip == 0U)
            return false;                      /* not a dotted IPv4 address */

        if(socket_ == FREERTOS_INVALID_SOCKET || socket_ == nullptr)
        {
            socket_ = FreeRTOS_socket(FREERTOS_AF_INET,
                                      FREERTOS_SOCK_STREAM,
                                      FREERTOS_IPPROTO_TCP);
            if(socket_ == FREERTOS_INVALID_SOCKET)
                return false;
        }

        TickType_t timeout =
            pdMS_TO_TICKS(static_cast<uint32_t>(timeoutMs < 0 ? 0 : timeoutMs));
        FreeRTOS_setsockopt(socket_, 0, FREERTOS_SO_RCVTIMEO,
                            &timeout, sizeof(timeout));

        freertos_sockaddr remote;
        std::memset(&remote, 0, sizeof(remote));
        remote.sin_family = FREERTOS_AF_INET;
        remote.sin_port = FreeRTOS_htons(port);
        remote.sin_address.ulIP_IPv4 = ip;

        if(FreeRTOS_connect(socket_, &remote, sizeof(remote)) != 0)
        {
            /* A failed socket cannot be reused for another attempt. */
            FreeRTOS_closesocket(socket_);
            socket_ = FREERTOS_INVALID_SOCKET;
            return false;
        }

        const TickType_t forever = portMAX_DELAY;
        FreeRTOS_setsockopt(socket_, 0, FREERTOS_SO_RCVTIMEO,
                            &forever, sizeof(forever));
        return true;
    }

    int send(
        const uint8_t* data,
        std::size_t size) override
    {
        if(socket_ == FREERTOS_INVALID_SOCKET ||
           socket_ == nullptr)
        {
            return -1;
        }

        if(data == nullptr || size == 0)
        {
            return 0;
        }


        return static_cast<int>(
            FreeRTOS_send(
                socket_,
                data,
                size,
                0));
    }


    int receive(
        uint8_t* data,
        std::size_t size) override
    {
        if(socket_ == FREERTOS_INVALID_SOCKET ||
           socket_ == nullptr)
        {
            return -1;
        }

        if(data == nullptr || size == 0)
        {
            return 0;
        }


        /* OSAL contract (as Linux recv()): > 0 bytes; 0 peer closed;
         * -1 with errno EAGAIN when the receive timeout expires.
         * FreeRTOS+TCP returns 0 on timeout and a negative errno when the
         * connection is closed, so map it. Without this the PVA server took
         * its 15 s idle timeout for a lost connection and closed every
         * client that sent nothing for 15 s (4.10.10). */
        const BaseType_t n =
            FreeRTOS_recv(
                socket_,
                data,
                size,
                0);

        if(n > 0)
            return static_cast<int>(n);

        if(n == 0)
        {
            errno = EAGAIN;
            return -1;
        }

        if(n == -pdFREERTOS_ERRNO_ENOTCONN)
            return 0;

        errno = EIO;
        return -1;
    }


    int receiveFor(
        uint8_t* data,
        std::size_t size,
        int timeoutMs) override
    {
        if(socket_ == FREERTOS_INVALID_SOCKET ||
           socket_ == nullptr ||
           data == nullptr ||
           size == 0)
        {
            return -1;
        }

        TickType_t timeout =
            pdMS_TO_TICKS(
                static_cast<uint32_t>(timeoutMs < 0 ? 0 : timeoutMs));

        FreeRTOS_setsockopt(
            socket_,
            0,
            FREERTOS_SO_RCVTIMEO,
            &timeout,
            sizeof(timeout));

        const BaseType_t n =
            FreeRTOS_recv(
                socket_,
                data,
                size,
                0);

        /* FreeRTOS+TCP: 0 = timed out, < 0 = closed or failed. */
        if(n > 0)
        {
            return static_cast<int>(n);
        }

        return n == 0 ? 0 : -1;
    }


    void setReceiveTimeoutSeconds(
        int seconds) override
    {
        if(socket_ == FREERTOS_INVALID_SOCKET ||
           socket_ == nullptr)
        {
            return;
        }


        TickType_t timeout;

        if(seconds < 0)
        {
            timeout = portMAX_DELAY;
        }
        else
        {
            timeout =
                pdMS_TO_TICKS(
                    static_cast<uint32_t>(seconds) * 1000U);
        }


        FreeRTOS_setsockopt(
            socket_,
            0,
            FREERTOS_SO_RCVTIMEO,
            &timeout,
            sizeof(timeout));
    }



    void setSendTimeoutMilliseconds(int milliseconds) override
    {
        if(socket_ == FREERTOS_INVALID_SOCKET || socket_ == nullptr ||
           milliseconds < 0)
            return;

        /* A bounded send is required: the monitor sender task and connection
         * teardown both rely on a blocked send returning within this time.
         * FREERTOS_SO_SNDTIMEO is checked at compile time (top of file), so a
         * FreeRTOS+TCP build without it cannot silently produce an
         * unbounded send. */
        TickType_t timeout = pdMS_TO_TICKS(static_cast<uint32_t>(milliseconds));
        if(FreeRTOS_setsockopt(socket_, 0, FREERTOS_SO_SNDTIMEO,
                               &timeout, sizeof(timeout)) != 0)
        {
            PVA_LOG(LogLevel::WARN,
                    "FreeRTOS: setting FREERTOS_SO_SNDTIMEO failed; "
                    "sends on this socket are unbounded");
        }
    }

    /**
     * @brief FreeRTOS_shutdown() starts a graceful close (FIN).
     *
     * TARGET VALIDATION REQUIRED: confirm on the deployed FreeRTOS+TCP version
     * that a task blocked in FreeRTOS_send()/FreeRTOS_recv() on this socket
     * returns promptly afterwards. Even if it does not, the send timeout still
     * bounds a blocked send.
     */
    void shutdown() override
    {
        if(socket_ != FREERTOS_INVALID_SOCKET &&
           socket_ != nullptr)
        {
            FreeRTOS_shutdown(socket_, FREERTOS_SHUT_RDWR);
        }
    }

    void close() override
    {
        if(socket_ != FREERTOS_INVALID_SOCKET &&
           socket_ != nullptr)
        {
            FreeRTOS_closesocket(socket_);

            socket_ =
                FREERTOS_INVALID_SOCKET;
        }
    }

    /**
     * @brief Numeric IPv4 address of the connected peer (logs, SPVA audit
     *        lines).
     */
    bool peerAddress(char* text, std::size_t size) const override
    {
        if(text == nullptr || size == 0 ||
           socket_ == FREERTOS_INVALID_SOCKET || socket_ == nullptr)
            return false;
        struct freertos_sockaddr remote;
        std::memset(&remote, 0, sizeof(remote));
        FreeRTOS_GetRemoteAddress(socket_, &remote);
        if(remote.sin_address.ulIP_IPv4 == 0)
            return false;
        char address[16];
        FreeRTOS_inet_ntoa(remote.sin_address.ulIP_IPv4, address);
        std::strncpy(text, address, size - 1);
        text[size - 1] = '\0';
        return true;
    }


private:

    Socket_t socket_;
};


/* ========================================================================
 * FreeRTOS UDP Socket
 * ======================================================================== */

/** @brief IUdpSocket on FreeRTOS+TCP. */
class FreeRTOSUdpSocket final : public IUdpSocket
{
public:

    /** @brief No socket yet; bind() creates it. */
    FreeRTOSUdpSocket()
        : socket_(FREERTOS_INVALID_SOCKET)
    {
    }


    /** @brief Closes the socket. */
    ~FreeRTOSUdpSocket() override
    {
        close();
    }


    bool bind(uint16_t port) override
    {
        /*
         * Create UDP socket.
         */
        if(socket_ == FREERTOS_INVALID_SOCKET)
        {
            socket_ = FreeRTOS_socket(
                FREERTOS_AF_INET,
                FREERTOS_SOCK_DGRAM,
                FREERTOS_IPPROTO_UDP);

            if(socket_ == FREERTOS_INVALID_SOCKET)
            {
                return false;
            }

            const TickType_t timeout = portMAX_DELAY;

            BaseType_t rc = FreeRTOS_setsockopt(
                socket_,
                0,
                FREERTOS_SO_RCVTIMEO,
                &timeout,
                sizeof(timeout));

            PVA_LOG(LogLevel::DEBUG, "UDP SO_RCVTIMEO rc=%ld timeout=%lu",
                   (long)rc,
                   (unsigned long)timeout);
        }

        PVA_LOG(LogLevel::DEBUG, "UDP socket before bind = %p", static_cast<void*>(socket_));
        freertos_sockaddr address;

        std::memset(
            &address,
            0,
            sizeof(address));

        address.sin_family =
            FREERTOS_AF_INET;

        address.sin_port =
            FreeRTOS_htons(port);

        /* PARAS_FREERTOS_UDP_BIND_ADDRESS: the address UDP sockets bind to.
         * The default is the libslirp guest address of the POSIX simulator.
         * On a board, use "0.0.0.0" (any address): CA and PVA name searches
         * arrive as broadcasts, and the board's own IP is not 10.0.2.15. */
        address.sin_address.ulIP_IPv4 = FreeRTOS_inet_addr(PARAS_FREERTOS_UDP_BIND_ADDRESS);
        int rc =FreeRTOS_bind(
                        socket_,
                        &address,
                        sizeof(address));

        if( rc < 0)
        {

        	PVA_LOG(LogLevel::ERROR, "UDP bind failed: port=%u socket=%p", port, static_cast<void*>(socket_));

        	close();
            return false;
        }
        PVA_LOG(LogLevel::DEBUG, "UDP bind port=%u rc=%ld socket=%p",
                port,
                (long)rc,
                static_cast<void*>(socket_));

        return true;
    }


    bool setReceiveTimeoutMilliseconds(
        int milliseconds) override
    {
        if(socket_ == FREERTOS_INVALID_SOCKET ||
           socket_ == nullptr ||
           milliseconds < 0)
        {
            return false;
        }

        /* bind() set portMAX_DELAY; FreeRTOS_recvfrom() then returns 0 (or
         * -pdFREERTOS_ERRNO_EWOULDBLOCK) when this timeout expires. */
        const TickType_t timeout =
            pdMS_TO_TICKS(static_cast<uint32_t>(milliseconds));

        return FreeRTOS_setsockopt(
                   socket_,
                   0,
                   FREERTOS_SO_RCVTIMEO,
                   &timeout,
                   sizeof(timeout)) == 0;
    }


    bool setBroadcastEnabled(
        bool enabled) override
    {
        if(socket_ == FREERTOS_INVALID_SOCKET ||
           socket_ == nullptr)
        {
            return false;
        }

#ifdef FREERTOS_SO_BROADCAST


        BaseType_t value =
            enabled ? pdTRUE : pdFALSE;

        return
            FreeRTOS_setsockopt(
                socket_,
                0,
                FREERTOS_SO_BROADCAST,
                &value,
                sizeof(value)) == 0;

#else

        /*
         * FreeRTOS+TCP configurations that do not expose
         * FREERTOS_SO_BROADCAST can still send to the
         * broadcast address through sendto().
         */
        (void) enabled;
        return true;

#endif
    }


    int sendTo(
        const uint8_t* data,
        std::size_t size,
        const char* address,
        uint16_t port) override
    {
        if(socket_ == FREERTOS_INVALID_SOCKET ||
           socket_ == nullptr)
        {
            return -1;
        }

        if(data == nullptr ||
           size == 0 ||
           address == nullptr)
        {
            return -1;
        }


        uint32_t destinationAddress =
            FreeRTOS_inet_addr(address);




        freertos_sockaddr destination;

        std::memset(
            &destination,
            0,
            sizeof(destination));

        destination.sin_family =
            FREERTOS_AF_INET;

        destination.sin_port =
            FreeRTOS_htons(port);

        destination.sin_address.ulIP_IPv4 =
            destinationAddress;


        return static_cast<int>(
            FreeRTOS_sendto(
                socket_,
                data,
                size,
                0,
                &destination,
                sizeof(destination)));
    }


    int receiveFrom(
        uint8_t* data,
        std::size_t size,
        char* address,
        std::size_t addressSize,
        uint16_t& port) override
    {
        if(socket_ == FREERTOS_INVALID_SOCKET ||
           socket_ == nullptr)
        {
            return -1;
        }

        if(data == nullptr ||
           size == 0)
        {
            return -1;
        }


        freertos_sockaddr sourceAddress;

        std::memset(
            &sourceAddress,
            0,
            sizeof(sourceAddress));

        socklen_t sourceAddressLength =
            sizeof(sourceAddress);


        BaseType_t result =
            FreeRTOS_recvfrom(
                socket_,
                data,
                size,
                0,
                &sourceAddress,
                &sourceAddressLength);

        PVA_LOG(LogLevel::DEBUG, "UDP recvfrom returned %ld", (long)result);
        if(result < 0)
        {
            return static_cast<int>(result);
        }


        port =
            FreeRTOS_ntohs(
                sourceAddress.sin_port);


        if(address != nullptr &&
           addressSize > 0)
        {
            char sourceString[16];

            FreeRTOS_inet_ntoa(
                sourceAddress.sin_address.ulIP_IPv4,
                sourceString);

            std::strncpy(
                address,
                sourceString,
                addressSize - 1);

            address[addressSize - 1] = '\0';
        }


        return static_cast<int>(result);
    }


    void close() override
    {
        if(socket_ != FREERTOS_INVALID_SOCKET &&
           socket_ != nullptr)
        {
            FreeRTOS_closesocket(socket_);

            socket_ =
                FREERTOS_INVALID_SOCKET;
        }
    }


private:

    Socket_t socket_;
};


/* ========================================================================
 * OSAL Socket Factories
 * ======================================================================== */

ITcpSocket* createTcpSocket(int /*fd*/)
{
    /*
     * FreeRTOS+TCP does not use POSIX integer file descriptors.
     *
     * The listening socket is created by listen().
     * An accepted Socket_t is wrapped directly by accept().
     */
    return new FreeRTOSTcpSocket();
}


IUdpSocket* createUdpSocket()
{
    return new FreeRTOSUdpSocket();
}


/**
 * @brief No host name in the network stack: $EPICS_HOSTNAME (e.g. from
 *        /paras/env), else "paras-freertos".
 */
bool hostName(char* buf, std::size_t size)
{
    if(buf == 0 || size == 0)
        return false;
    const char* name = std::getenv("EPICS_HOSTNAME");
    if(name == 0 || name[0] == '\0')
        name = "paras-freertos";
    std::size_t n = 0;
    while(name[n] != '\0' && n + 1 < size)
    {
        buf[n] = name[n];
        ++n;
    }
    buf[n] = '\0';
    return true;
}

} // namespace osal
} // namespace pva
