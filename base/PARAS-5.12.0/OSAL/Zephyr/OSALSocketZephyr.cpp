// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file OSALSocketZephyr.cpp
 * @brief OSAL sockets on Zephyr, through its BSD sockets under the POSIX names.
 *        Implements OSALSocket.h.
 */
#include "OSALSocket.h"
#include "OSALConfig.h"

#if OSAL_IS_ZEPHYR

/*
 * Sockets on Zephyr, through its BSD sockets under the POSIX names
 * (CONFIG_NET_SOCKETS + CONFIG_POSIX_API). The code follows the Linux backend
 * (OSAL/Linux/OSALSocketLinux.cpp); differences, all because of what Zephyr's
 * stack does and does not do:
 *
 *  1. shutdown() from another task. PARAS calls ITcpSocket::shutdown() on a
 *     socket whose owner may be blocked in receive() (PVA after a failed
 *     send, CA when reaping a circuit), and expects that receive to return.
 *     zsock_shutdown() has no effect in Zephyr, so receive() and
 *     receiveFor() never block in recv(): they wait in poll() slices of
 *     PARAS_ZEPHYR_SOCKET_SLICE_MS and check a "shut" flag between slices.
 *     A send blocked in another task is not woken; the send timeout bounds
 *     it (PVA 2 s, CA 5 s).
 *  2. Receive timeouts are kept here (setReceiveTimeoutSeconds() is honoured
 *     by the poll loop, not SO_RCVTIMEO). A timeout returns -1 with errno
 *     EAGAIN, as SO_RCVTIMEO does on Linux, which PVA uses to tell an echo
 *     timeout from an error.
 *  3. The UDP socket waits in poll() for at most 200 ms per receiveFrom(),
 *     the same bound the Linux backend sets with SO_RCVTIMEO, so the search
 *     and CA UDP loops see their stop flag.
 *  4. SO_REUSEADDR, SO_BROADCAST and TCP_NODELAY are requested but a stack
 *     that does not support one (e.g. some offloaded stacks) is not an
 *     error: Zephyr's native IPv4 stack sends to broadcast addresses without
 *     SO_BROADCAST.
 *  5. connect() is a blocking connect bounded by Zephyr's own connect
 *     timeout (CONFIG_NET_SOCKETS_CONNECT_TIMEOUT), not by timeoutMs; host
 *     names need CONFIG_DNS_RESOLVER. (TCP client device supports are not
 *     built for RTOS images yet; see config/components.mk.)
 */

#include "OSALAtomic.h"
#include "OSALTime.h"
#include "../../PVA/PVALog.h"

#include <zephyr/kernel.h>

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <sys/socket.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <poll.h>
#include <unistd.h>
#if defined(CONFIG_DNS_RESOLVER)
#include <netdb.h>
#endif

/* Longest time a receive waits before it looks at the shut flag again: the
 * delay between shutdown() and the blocked receive() returning. */
#ifndef PARAS_ZEPHYR_SOCKET_SLICE_MS
#define PARAS_ZEPHYR_SOCKET_SLICE_MS 50
#endif

namespace pva {
namespace osal {

namespace {

/**
 * @brief poll() one descriptor for input, retrying on EINTR. >0 ready, 0
 *        timeout, <0 error.
 */
int pollIn(int fd, int timeoutMs, short& revents)
{
    pollfd p{};
    p.fd = fd;
    p.events = POLLIN;
    int ready;
    do
        ready = ::poll(&p, 1, timeoutMs);
    while(ready < 0 && errno == EINTR);
    revents = p.revents;
    return ready;
}

/**
 * @brief Socket option that a stack may not support: report it once, go on.
 */
void optionalOption(int fd, int level, int name, const char* what)
{
    int yes = 1;
    if(::setsockopt(fd, level, name, &yes, sizeof(yes)) < 0)
    {
        static Atomic<bool> reported(false);
        if(!reported.exchange(true))
            PVA_LOG(LogLevel::INFO,
                    "Zephyr sockets: %s not supported here (errno %d); continuing without it",
                    what, errno);
    }
}

} // namespace

/** @brief ITcpSocket on Zephyr BSD sockets. */
class ZephyrTcpSocket final : public ITcpSocket
{
public:
    explicit ZephyrTcpSocket(int fd = -1)
        : fd_(fd), shut_(false), receiveTimeoutMs_(0)
    {
    }

    /** @brief Closes the socket. */
    ~ZephyrTcpSocket() override
    {
        close();
    }

    bool listen(uint16_t port, int backlog) override
    {
        if(fd_ < 0)
        {
            fd_ = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
            if(fd_ < 0)
                return false;
        }

        optionalOption(fd_, SOL_SOCKET, SO_REUSEADDR, "SO_REUSEADDR");

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port);
        addr.sin_addr.s_addr = htonl(INADDR_ANY);

        if(::bind(fd_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0)
            return false;

        return ::listen(fd_, backlog) == 0;
    }

    uint16_t localPort() const override
    {
        sockaddr_in addr{};
        socklen_t len = sizeof(addr);
        if(fd_ < 0 || ::getsockname(fd_, reinterpret_cast<sockaddr*>(&addr), &len) < 0)
            return 0;
        return ntohs(addr.sin_port);
    }

    bool connect(const char* address, uint16_t port, int timeoutMs) override
    {
        (void)timeoutMs;                  /* see 5. above */
        if(fd_ >= 0)
            close();
        shut_.store(false);

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port);
        if(::inet_pton(AF_INET, address, &addr.sin_addr) != 1)
        {
#if defined(CONFIG_DNS_RESOLVER)
            addrinfo hints{};
            hints.ai_family = AF_INET;
            hints.ai_socktype = SOCK_STREAM;
            addrinfo* found = nullptr;
            if(::getaddrinfo(address, nullptr, &hints, &found) != 0 || found == nullptr)
                return false;
            addr.sin_addr = reinterpret_cast<sockaddr_in*>(found->ai_addr)->sin_addr;
            ::freeaddrinfo(found);
#else
            return false;
#endif
        }

        fd_ = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if(fd_ < 0)
            return false;
        if(::connect(fd_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0)
        {
            close();
            return false;
        }
        optionalOption(fd_, IPPROTO_TCP, TCP_NODELAY, "TCP_NODELAY");
        return true;
    }

    /**
     * @brief Waits at most 200 ms, so the server loop can stop cleanly; nullptr
     *        on timeout (normal) or error.
     */
    ITcpSocket* accept() override
    {
        if(fd_ < 0)
            return nullptr;

        short revents = 0;
        const int ready = pollIn(fd_, 200, revents);
        if(ready == 0)
            return nullptr;
        if(ready < 0)
        {
            PVA_LOG(LogLevel::ERROR, "Zephyr poll() before accept failed: fd=%d errno=%d (%s)",
                    fd_, errno, strerror(errno));
            return nullptr;
        }

        const int clientFd = ::accept(fd_, nullptr, nullptr);
        if(clientFd < 0)
        {
            PVA_LOG(LogLevel::ERROR, "Zephyr accept() failed: fd=%d errno=%d (%s)",
                    fd_, errno, strerror(errno));
            return nullptr;
        }

        /* CA and PVA write a reply as header then payload: no Nagle delay
         * (as EPICS rsrv and PVXS). */
        optionalOption(clientFd, IPPROTO_TCP, TCP_NODELAY, "TCP_NODELAY");
        return new ZephyrTcpSocket(clientFd);
    }

    int send(const uint8_t* data, std::size_t size) override
    {
        if(fd_ < 0 || shut_.load())
        {
            errno = EPIPE;
            return -1;
        }
        return static_cast<int>(::send(fd_, data, size, 0));
    }

    /**
     * @brief Blocking receive with the timeout of setReceiveTimeoutSeconds()
     *        (none by default); returns early with -1 after shutdown().
     */
    int receive(uint8_t* data, std::size_t size) override
    {
        const int timeoutMs = receiveTimeoutMs_;
        const uint64_t deadline = timeoutMs > 0 ? monotonicMilliseconds() + static_cast<uint64_t>(timeoutMs) : 0u;

        for(;;)
        {
            int slice = PARAS_ZEPHYR_SOCKET_SLICE_MS;
            if(deadline != 0u)
            {
                const uint64_t now = monotonicMilliseconds();
                if(now >= deadline)
                {
                    errno = EAGAIN;                       /* as SO_RCVTIMEO */
                    return -1;
                }
                if(deadline - now < static_cast<uint64_t>(slice))
                    slice = static_cast<int>(deadline - now);
            }

            const int n = receiveSlice(data, size, slice);
            if(n != kNothingYet)
                return n;
        }
    }

    /**
     * @brief > 0 bytes, 0 nothing within timeoutMs, -1 closed / failed / shut.
     */
    int receiveFor(uint8_t* data, std::size_t size, int timeoutMs) override
    {
        if(data == nullptr || size == 0)
            return -1;
        const uint64_t deadline = monotonicMilliseconds() + static_cast<uint64_t>(timeoutMs < 0 ? 0 : timeoutMs);
        for(;;)
        {
            const uint64_t now = monotonicMilliseconds();
            int slice = 0;
            if(deadline > now)
                slice = deadline - now < static_cast<uint64_t>(PARAS_ZEPHYR_SOCKET_SLICE_MS)
                            ? static_cast<int>(deadline - now)
                            : PARAS_ZEPHYR_SOCKET_SLICE_MS;
            const int n = receiveSlice(data, size, slice);
            if(n == kNothingYet)
            {
                if(slice == 0)
                    return 0;                             /* timeoutMs elapsed */
                continue;
            }
            return n == 0 ? -1 : n;                       /* 0: peer closed */
        }
    }

    void setReceiveTimeoutSeconds(int seconds) override
    {
        receiveTimeoutMs_ = seconds > 0 ? seconds * 1000 : 0;
    }

    void setSendTimeoutMilliseconds(int milliseconds) override
    {
        if(fd_ < 0 || milliseconds < 0)
            return;
        timeval tv{};
        tv.tv_sec = milliseconds / 1000;
        tv.tv_usec = (milliseconds % 1000) * 1000;
        if(::setsockopt(fd_, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv)) < 0)
        {
            static Atomic<bool> reported(false);
            if(!reported.exchange(true))
                PVA_LOG(LogLevel::WARN,
                        "Zephyr sockets: SO_SNDTIMEO not supported (errno %d); a stalled "
                        "client can block a send (enable CONFIG_NET_CONTEXT_SNDTIMEO)", errno);
        }
    }

    /**
     * @brief Any task may call this.
     *
     * The owner's receive returns within one slice.
     */
    void shutdown() override
    {
        shut_.store(true);
        if(fd_ >= 0)
            ::shutdown(fd_, SHUT_RDWR);           /* no effect today; harmless */
    }

    void close() override
    {
        if(fd_ >= 0)
        {
            ::close(fd_);
            fd_ = -1;
        }
    }

private:
    static const int kNothingYet = -2;

    /**
     * @brief One wait of at most sliceMs (0: just look).
     *
     * Returns bytes received, 0 if the peer closed, -1 on error or after
     * shutdown(), kNothingYet if nothing arrived.
     */
    int receiveSlice(uint8_t* data, std::size_t size, int sliceMs)
    {
        if(fd_ < 0 || shut_.load())
        {
            errno = ECONNABORTED;
            return -1;
        }
        short revents = 0;
        const int ready = pollIn(fd_, sliceMs, revents);
        if(shut_.load())
        {
            errno = ECONNABORTED;
            return -1;
        }
        if(ready == 0)
            return kNothingYet;
        if(ready < 0)
            return -1;
        if((revents & POLLNVAL) != 0)
        {
            errno = EBADF;
            return -1;
        }

        ssize_t n;
        do
            n = ::recv(fd_, data, size, MSG_DONTWAIT);
        while(n < 0 && errno == EINTR);
        if(n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
            return kNothingYet;
        return static_cast<int>(n);
    }

    int fd_;
    Atomic<bool> shut_;
    int receiveTimeoutMs_;                /* owner task only; 0 = none */
};

/** @brief IUdpSocket on Zephyr BSD sockets. */
class ZephyrUdpSocket final : public IUdpSocket
{
public:
    /** @brief No socket yet; bind() creates it. */
    ZephyrUdpSocket() : fd_(-1) {}

    /** @brief Closes the socket. */
    ~ZephyrUdpSocket() override
    {
        close();
    }

    bool bind(uint16_t port) override
    {
        fd_ = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if(fd_ < 0)
            return false;

        optionalOption(fd_, SOL_SOCKET, SO_REUSEADDR, "SO_REUSEADDR");

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port);
        addr.sin_addr.s_addr = htonl(INADDR_ANY);

        if(::bind(fd_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0)
        {
            close();
            return false;
        }
        return true;
    }

    bool setBroadcastEnabled(bool enabled) override
    {
        if(fd_ < 0)
            return false;
        if(enabled)
            optionalOption(fd_, SOL_SOCKET, SO_BROADCAST, "SO_BROADCAST");
        return true;
    }

    int sendTo(const uint8_t* data, std::size_t size,
               const char* address, uint16_t port) override
    {
        sockaddr_in destination{};
        destination.sin_family = AF_INET;
        destination.sin_port = htons(port);
        if(::inet_pton(AF_INET, address, &destination.sin_addr) != 1)
            return -1;
        return static_cast<int>(::sendto(fd_, data, size, 0,
                                         reinterpret_cast<sockaddr*>(&destination),
                                         sizeof(destination)));
    }

    /**
     * @brief Waits at most 200 ms (see 3. above): -1 with errno EAGAIN on
     *        timeout.
     */
    int receiveFrom(uint8_t* data, std::size_t size,
                    char* address, std::size_t addressSize,
                    uint16_t& port) override
    {
        if(fd_ < 0)
            return -1;
        short revents = 0;
        const int ready = pollIn(fd_, 200, revents);
        if(ready == 0)
        {
            errno = EAGAIN;
            return -1;
        }
        if(ready < 0)
            return -1;

        sockaddr_in source{};
        socklen_t sourceLen = sizeof(source);
        const int n = static_cast<int>(::recvfrom(fd_, data, size, MSG_DONTWAIT,
                                                  reinterpret_cast<sockaddr*>(&source),
                                                  &sourceLen));
        if(n < 0)
            return n;

        if(address != nullptr && addressSize > 0)
            ::inet_ntop(AF_INET, &source.sin_addr, address, addressSize);
        port = ntohs(source.sin_port);
        return n;
    }

    void close() override
    {
        if(fd_ >= 0)
        {
            ::close(fd_);
            fd_ = -1;
        }
    }

private:
    int fd_;
};

ITcpSocket* createTcpSocket(int fd)
{
    return new ZephyrTcpSocket(fd);
}

IUdpSocket* createUdpSocket()
{
    return new ZephyrUdpSocket();
}

/**
 * @brief No host name in the network stack: $EPICS_HOSTNAME (e.g. from
 *        /paras/env), else "paras-zephyr".
 */
bool hostName(char* buf, std::size_t size)
{
    if(buf == 0 || size == 0)
        return false;
    const char* name = std::getenv("EPICS_HOSTNAME");
    if(name == 0 || name[0] == '\0')
        name = "paras-zephyr";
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

#endif /* OSAL_IS_ZEPHYR */
