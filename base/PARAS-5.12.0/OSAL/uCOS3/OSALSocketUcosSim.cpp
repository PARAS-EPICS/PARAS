// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file OSALSocketUcosSim.cpp
 * @brief OSAL sockets for the uC/OS-III POSIX simulator, on the host's BSD
 *        sockets, polled so a task never blocks in a host call. Implements
 *        OSALSocket.h.
 */
#include "OSALSocket.h"
#include "OSALConfig.h"

#if OSAL_IS_UCOS3

#if !(defined(__linux__) || defined(__APPLE__))
#error "OSALSocketUcosSim.cpp is for the uC/OS-III POSIX simulator. A uC/OS-III \
target needs a socket layer for its TCP/IP stack (e.g. uC/TCP-IP)."
#endif

#include "OSALUcos.h"

#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

namespace pva {
namespace osal {

/*
 * Sockets for the uC/OS-III POSIX simulator, on the host's BSD sockets.
 *
 * A task must never block inside a host call: uC/OS-III would still count it
 * as running, so lower-priority tasks would stop, and the tick signal
 * interrupts the call with EINTR anyway. Every wait is therefore a
 * zero-timeout poll() followed by OSTimeDly(1 tick), until the socket is
 * ready or the timeout expires. Data moves with MSG_DONTWAIT. Each wait
 * adds up to one tick (10 ms at the simulator's 100 Hz) when the data is not
 * there yet, and a client request needs several: a one-shot pvget (UDP
 * search, accept, connection validation, channel create, GET init, GET) waits
 * 8 to 10 times, so 50 to 100 ms at 100 Hz (101 ms measured with
 * m9-capture), a caget fewer (45 ms). With OS_CFG_TICK_RATE_HZ 1000 in the
 * simulator's os_cfg_app.h it is ten times less. Blocking in the host instead
 * would stop lower-priority tasks, so this is the port's design, not a fault.
 *
 * Results match the Linux implementation callers are written for:
 *  - accept() and UDP receiveFrom() give up after 200 ms (nullptr / -1),
 *    so server loops can check their running flag;
 *  - TCP receive() honours setReceiveTimeoutSeconds() (0 = wait forever);
 *    on timeout it returns -1 with errno EAGAIN; 0 means the peer closed;
 *  - send() honours setSendTimeoutMilliseconds() and may send part of the
 *    data; it returns -1 if nothing could be sent;
 *  - shutdown() or close() from another task ends a pending wait.
 */

namespace {

const int POLL_TIMEOUT_MS = 200;

/**
 * @brief The host's monotonic clock in milliseconds (for the polled timeouts).
 */
int64_t monotonicMs()
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return static_cast<int64_t>(t.tv_sec) * 1000 + t.tv_nsec / 1000000;
}

/**
 * @brief Wait until *fdRef is ready for `events`, without blocking in the host.
 *        timeoutMs < 0 waits forever.
 *
 * Returns 1 ready, 0 timed out, -1 error or socket closed meanwhile (*fdRef <
 * 0).
 */
int waitReady(const volatile int* fdRef, short events, int timeoutMs)
{
    const int64_t deadline = timeoutMs < 0 ? 0 : monotonicMs() + timeoutMs;
    for(;;)
    {
        const int fd = *fdRef;
        if(fd < 0)
            return -1;

        struct pollfd p;
        p.fd = fd;
        p.events = events;
        p.revents = 0;
        const int n = ::poll(&p, 1, 0);
        if(n > 0)
        {
            if(p.revents & POLLNVAL)
                return -1;
            return 1;                    /* ready, or error/hang-up to report */
        }
        if(n < 0 && errno != EINTR)
            return -1;

        if(timeoutMs >= 0 && monotonicMs() >= deadline)
            return 0;

        ucos::delayTicks(1u);
    }
}

} // namespace

/**
 * @brief ITcpSocket for the uC/OS-III simulator: host sockets, polled (see the
 *        file description).
 */
class UcosSimTcpSocket final : public ITcpSocket
{
public:
    explicit UcosSimTcpSocket(int fd = -1)
        : fd_(fd), receiveTimeoutMs_(-1), sendTimeoutMs_(-1)
    {
    }

    /** @brief Closes the socket. */
    ~UcosSimTcpSocket() override
    {
        close();
    }

    bool listen(uint16_t port, int backlog) override
    {
        if(fd_ < 0)
            fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
        if(fd_ < 0)
            return false;
        int yes = 1;
        if(::setsockopt(fd_, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes)) < 0)
            return false;
        sockaddr_in addr;
        std::memset(&addr, 0, sizeof(addr));
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port);
        addr.sin_addr.s_addr = htonl(INADDR_ANY);
        if(::bind(fd_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0)
            return false;
        return ::listen(fd_, backlog) == 0;
    }

    ITcpSocket* accept() override
    {
        if(waitReady(&fd_, POLLIN, POLL_TIMEOUT_MS) <= 0)
            return nullptr;
        const int listenFd = fd_;
        if(listenFd < 0)
            return nullptr;
        const int clientFd = ::accept(listenFd, nullptr, nullptr);
        if(clientFd < 0)
            return nullptr;
        return new UcosSimTcpSocket(clientFd);
    }

    int send(const uint8_t* data, std::size_t size) override
    {
        if(size == 0)
            return 0;
        const int64_t deadline =
            sendTimeoutMs_ < 0 ? 0 : monotonicMs() + sendTimeoutMs_;
        std::size_t sent = 0;
        while(sent < size)
        {
            const int fd = fd_;
            if(fd < 0)
                break;
            const ssize_t n = ::send(fd, data + sent, size - sent,
                                     MSG_DONTWAIT | MSG_NOSIGNAL);
            if(n > 0)
            {
                sent += static_cast<std::size_t>(n);
                continue;
            }
            if(n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)
                break;                                    /* real error */
            int remaining = -1;
            if(sendTimeoutMs_ >= 0)
            {
                const int64_t left = deadline - monotonicMs();
                if(left <= 0)
                    break;                                /* timed out */
                remaining = static_cast<int>(left);
            }
            if(waitReady(&fd_, POLLOUT, remaining) <= 0)
                break;
        }
        if(sent == 0)
        {
            if(errno == 0)
                errno = EAGAIN;
            return -1;
        }
        return static_cast<int>(sent);
    }

    int receive(uint8_t* data, std::size_t size) override
    {
        const int ready = waitReady(&fd_, POLLIN, receiveTimeoutMs_);
        if(ready == 0)
        {
            errno = EAGAIN;                               /* idle timeout */
            return -1;
        }
        if(ready < 0)
            return -1;
        const int fd = fd_;
        if(fd < 0)
            return -1;
        for(;;)
        {
            const ssize_t n = ::recv(fd, data, size, MSG_DONTWAIT);
            if(n < 0 && errno == EINTR)
                continue;
            return static_cast<int>(n);                   /* 0 = peer closed */
        }
    }

    int receiveFor(uint8_t* data, std::size_t size, int timeoutMs) override
    {
        if(data == nullptr || size == 0)
            return -1;
        const int ready = waitReady(&fd_, POLLIN, timeoutMs < 0 ? 0 : timeoutMs);
        if(ready == 0)
            return 0;                                     /* nothing yet */
        const int fd = fd_;
        if(ready < 0 || fd < 0)
            return -1;
        for(;;)
        {
            const ssize_t n = ::recv(fd, data, size, MSG_DONTWAIT);
            if(n < 0 && errno == EINTR)
                continue;
            if(n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
                return 0;
            return n > 0 ? static_cast<int>(n) : -1;      /* 0: peer closed */
        }
    }

    void setReceiveTimeoutSeconds(int seconds) override
    {
        receiveTimeoutMs_ = seconds <= 0 ? -1 : seconds * 1000;
    }

    void setSendTimeoutMilliseconds(int milliseconds) override
    {
        sendTimeoutMs_ = milliseconds < 0 ? -1 : milliseconds;
    }

    void shutdown() override
    {
        if(fd_ >= 0)
            ::shutdown(fd_, SHUT_RDWR);
    }

    void close() override
    {
        const int fd = fd_;
        if(fd >= 0)
        {
            fd_ = -1;
            ::close(fd);
        }
    }

private:
    volatile int fd_;
    int receiveTimeoutMs_;      /* -1: wait forever */
    int sendTimeoutMs_;         /* -1: wait forever */
};

/** @brief IUdpSocket for the uC/OS-III simulator: host sockets, polled. */
class UcosSimUdpSocket final : public IUdpSocket
{
public:
    /** @brief No socket yet; bind() creates it. */
    UcosSimUdpSocket() : fd_(-1) {}

    /** @brief Closes the socket. */
    ~UcosSimUdpSocket() override
    {
        close();
    }

    bool bind(uint16_t port) override
    {
        const int fd = ::socket(AF_INET, SOCK_DGRAM, 0);
        if(fd < 0)
            return false;
        int yes = 1;
        sockaddr_in addr;
        std::memset(&addr, 0, sizeof(addr));
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port);
        addr.sin_addr.s_addr = INADDR_ANY;
        if(::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes)) < 0 ||
           ::bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0)
        {
            ::close(fd);
            return false;
        }
        fd_ = fd;
        return true;
    }

    bool setBroadcastEnabled(bool enabled) override
    {
        int value = enabled ? 1 : 0;
        return fd_ >= 0 &&
               ::setsockopt(fd_, SOL_SOCKET, SO_BROADCAST, &value, sizeof(value)) == 0;
    }

    int sendTo(const uint8_t* data, std::size_t size,
               const char* address, uint16_t port) override
    {
        sockaddr_in destination;
        std::memset(&destination, 0, sizeof(destination));
        destination.sin_family = AF_INET;
        destination.sin_port = htons(port);
        if(::inet_pton(AF_INET, address, &destination.sin_addr) != 1)
            return -1;
        const int fd = fd_;
        if(fd < 0)
            return -1;
        /* A datagram socket is almost never full; if it is, wait briefly. */
        for(int attempt = 0; attempt < 2; ++attempt)
        {
            const ssize_t n = ::sendto(fd, data, size, MSG_DONTWAIT,
                                       reinterpret_cast<sockaddr*>(&destination),
                                       sizeof(destination));
            if(n >= 0 || (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR))
                return static_cast<int>(n);
            if(waitReady(&fd_, POLLOUT, POLL_TIMEOUT_MS) <= 0)
                break;
        }
        return -1;
    }

    int receiveFrom(uint8_t* data, std::size_t size,
                    char* address, std::size_t addressSize,
                    uint16_t& port) override
    {
        const int ready = waitReady(&fd_, POLLIN, POLL_TIMEOUT_MS);
        if(ready <= 0)
        {
            if(ready == 0)
                errno = EAGAIN;
            return -1;
        }
        const int fd = fd_;
        if(fd < 0)
            return -1;
        sockaddr_in source;
        socklen_t sourceLen = sizeof(source);
        const ssize_t n = ::recvfrom(fd, data, size, MSG_DONTWAIT,
                                     reinterpret_cast<sockaddr*>(&source), &sourceLen);
        if(n < 0)
            return static_cast<int>(n);
        if(address != nullptr && addressSize > 0)
            ::inet_ntop(AF_INET, &source.sin_addr, address,
                        static_cast<socklen_t>(addressSize));
        port = ntohs(source.sin_port);
        return static_cast<int>(n);
    }

    void close() override
    {
        const int fd = fd_;
        if(fd >= 0)
        {
            fd_ = -1;
            ::close(fd);
        }
    }

private:
    volatile int fd_;
};

ITcpSocket* createTcpSocket(int fd)
{
    return new UcosSimTcpSocket(fd);
}

IUdpSocket* createUdpSocket()
{
    return new UcosSimUdpSocket();
}

bool hostName(char* buf, std::size_t size)
{
    if(buf == 0 || size == 0)
        return false;
    if(::gethostname(buf, size) != 0)
        return false;
    buf[size - 1] = '\0';
    return buf[0] != '\0';
}

} // namespace osal
} // namespace pva

#endif /* OSAL_IS_UCOS3 */
