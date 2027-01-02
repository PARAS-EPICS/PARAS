// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file OSALSocketLinux.cpp
 * @brief TCP and UDP sockets (OSALSocket.h) for the PVA and CA servers: listen,
 *        accept, connect, send and receive with timeouts, UDP broadcast for
 *        searches and beacons.
 *
 * Linux: BSD sockets; TCP_NODELAY (small replies go out at once), MSG_NOSIGNAL
 * (a closed peer gives an error, not SIGPIPE), SO_REUSEADDR (a restarted IOC
 * can bind its port again at once).
 */
#include "OSALSocketLinux.h"

#include <cerrno>
#include <cstring>
#include <cstdio>
#include <unistd.h>
#include <sys/socket.h>
#include <poll.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/tcp.h>
#include "../../PVA/PVALog.h"

namespace pva {
namespace osal {

/** @brief ITcpSocket on a BSD socket descriptor. */
class LinuxTcpSocket final : public ITcpSocket
{
public:
    explicit LinuxTcpSocket(int fd = -1)
        : fd_(fd)
    {
    }

    /** @brief Closes the socket. */
    ~LinuxTcpSocket() override
    {
        close();
    }

    bool listen(uint16_t port, int backlog) override
    {
        if(fd_ < 0)
        {
            fd_ = ::socket(AF_INET, SOCK_STREAM, 0);

}

        int yes = 1;
        if(::setsockopt(fd_, SOL_SOCKET, SO_REUSEADDR,
                        &yes, sizeof(yes)) < 0)
            return false;

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port);
        addr.sin_addr.s_addr = htonl(INADDR_ANY);

        if(::bind(fd_, reinterpret_cast<sockaddr*>(&addr),
                  sizeof(addr)) < 0)
            return false;

        if(::listen(fd_, backlog) < 0)
            return false;

        return true;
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
        if(fd_ >= 0)
            close();
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port);
        if(::inet_pton(AF_INET, address, &addr.sin_addr) != 1)
        {
            addrinfo hints{};
            hints.ai_family = AF_INET;
            hints.ai_socktype = SOCK_STREAM;
            addrinfo* found = 0;
            if(::getaddrinfo(address, 0, &hints, &found) != 0 || found == 0)
                return false;
            addr.sin_addr = reinterpret_cast<sockaddr_in*>(found->ai_addr)->sin_addr;
            ::freeaddrinfo(found);
        }
        fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
        if(fd_ < 0)
            return false;
        /* Non-blocking connect, bounded by timeoutMs. */
        const int flags = ::fcntl(fd_, F_GETFL, 0);
        ::fcntl(fd_, F_SETFL, flags | O_NONBLOCK);
        int rc = ::connect(fd_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
        if(rc < 0 && errno == EINPROGRESS)
        {
            fd_set writable;
            FD_ZERO(&writable);
            FD_SET(fd_, &writable);
            timeval tv{};
            tv.tv_sec = timeoutMs / 1000;
            tv.tv_usec = (timeoutMs % 1000) * 1000;
            rc = ::select(fd_ + 1, 0, &writable, 0, &tv) == 1 ? 0 : -1;
            if(rc == 0)
            {
                int error = 0;
                socklen_t errorLen = sizeof(error);
                ::getsockopt(fd_, SOL_SOCKET, SO_ERROR, &error, &errorLen);
                rc = error == 0 ? 0 : -1;
            }
        }
        if(rc < 0)
        {
            close();
            return false;
        }
        ::fcntl(fd_, F_SETFL, flags);
        int yes = 1;   // request/response protocols: no Nagle delay
        ::setsockopt(fd_, IPPROTO_TCP, TCP_NODELAY, &yes, sizeof(yes));
        return true;
    }

/**
 * @brief Wait at most a short time for a client (select), so the server can
 *        stop without closing the socket under another thread.
 *
 * A timeout or EINTR is not an error: nullptr, and the caller loops.
 */
ITcpSocket* accept() override
{
    // Bounded wait lets the server stop cleanly without relying on closing
    // a listening descriptor from another thread to interrupt accept().
    const int listenFd = fd_;
    if(listenFd < 0) return nullptr;
    fd_set readSet;
    FD_ZERO(&readSet);
    FD_SET(listenFd, &readSet);
    timeval timeout{};
    timeout.tv_usec = 200000;
    const int ready = ::select(listenFd + 1, &readSet, nullptr, nullptr, &timeout);

    // A timeout is expected when no client is connecting. It is not an
    // accept failure. EINTR is also transient and will be handled by the
    // caller's next loop iteration.
    if(ready == 0)
        return nullptr;

    if(ready < 0)
    {
        if(errno == EINTR)
            return nullptr;

        PVA_LOG(LogLevel::ERROR,
                "Linux select() before accept failed: fd=%d errno=%d (%s)",
                listenFd,
                errno,
                strerror(errno));
        return nullptr;
    }

    int clientFd = ::accept(listenFd, nullptr, nullptr);

    if(clientFd < 0)
    {
        PVA_LOG(LogLevel::ERROR,
                "Linux accept() failed: fd=%d errno=%d (%s)",
                fd_,
                errno,
                strerror(errno));

        return nullptr;
    }

    PVA_LOG(LogLevel::DEBUG,
            "Linux accept(): server_fd=%d client_fd=%d",
            fd_,
            clientFd);

    /* CA and PVA are request/response protocols, and the servers write a
     * reply as header then payload: with Nagle the payload waited for the
     * client's delayed ACK (~40 ms per reply). EPICS rsrv and PVXS also set
     * TCP_NODELAY on accepted connections. */
    int yes = 1;
    ::setsockopt(clientFd, IPPROTO_TCP, TCP_NODELAY, &yes, sizeof(yes));

    return new LinuxTcpSocket(clientFd);
}
    int send(const uint8_t* data, std::size_t size) override
    {
        #ifdef MSG_NOSIGNAL
        return static_cast<int>(::send(fd_, data, size, MSG_NOSIGNAL));
#else
        return static_cast<int>(::send(fd_, data, size, 0));
#endif
    }

    int receive(uint8_t* data, std::size_t size) override
    {
        return static_cast<int>(::recv(fd_, data, size, 0));
    }

    int receiveFor(uint8_t* data, std::size_t size, int timeoutMs) override
    {
        if(fd_ < 0 || data == nullptr || size == 0)
            return -1;
        pollfd p{};
        p.fd = fd_;
        p.events = POLLIN;
        int ready;
        do
            ready = ::poll(&p, 1, timeoutMs < 0 ? 0 : timeoutMs);
        while(ready < 0 && errno == EINTR);
        if(ready == 0)
            return 0;                                     /* nothing yet */
        if(ready < 0)
            return -1;
        ssize_t n;
        do
            n = ::recv(fd_, data, size, MSG_DONTWAIT);
        while(n < 0 && errno == EINTR);
        if(n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
            return 0;
        return n > 0 ? static_cast<int>(n) : -1;          /* 0: peer closed */
    }

    void setReceiveTimeoutSeconds(int seconds) override
    {
        timeval tv{};
        tv.tv_sec = seconds;
        tv.tv_usec = 0;
        ::setsockopt(fd_, SOL_SOCKET, SO_RCVTIMEO,
                     &tv, sizeof(tv));
    }

    void setSendTimeoutMilliseconds(int milliseconds) override
    {
        if(fd_ < 0 || milliseconds < 0)
            return;

        timeval tv{};
        tv.tv_sec = milliseconds / 1000;
        tv.tv_usec = (milliseconds % 1000) * 1000;
        ::setsockopt(fd_, SOL_SOCKET, SO_SNDTIMEO,
                     &tv, sizeof(tv));
    }

    bool peerAddress(char* text, std::size_t size) const override
    {
        sockaddr_in addr{};
        socklen_t len = sizeof(addr);
        if(fd_ < 0 || text == nullptr || size == 0 ||
           ::getpeername(fd_, reinterpret_cast<sockaddr*>(&addr), &len) < 0 ||
           addr.sin_family != AF_INET)
            return false;
        return ::inet_ntop(AF_INET, &addr.sin_addr, text, static_cast<socklen_t>(size)) != nullptr;
    }

    void shutdown() override
    {
        if(fd_ >= 0)
            ::shutdown(fd_, SHUT_RDWR);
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

/** @brief IUdpSocket on a BSD socket descriptor. */
class LinuxUdpSocket final : public IUdpSocket
{
public:
    /** @brief No socket yet; bind() creates it. */
    LinuxUdpSocket()
        : fd_(-1)
    {
    }

    /** @brief Closes the socket. */
    ~LinuxUdpSocket() override
    {
        close();
    }

    bool bind(uint16_t port)
    {
        fd_ = ::socket(AF_INET, SOCK_DGRAM, 0);

        if(fd_ < 0)
            return false;

        timeval receiveTimeout{};
        receiveTimeout.tv_usec = 200000;
        ::setsockopt(fd_, SOL_SOCKET, SO_RCVTIMEO,
                     &receiveTimeout, sizeof(receiveTimeout));

        int yes = 1;

        if(::setsockopt(fd_,
                        SOL_SOCKET,
                        SO_REUSEADDR,
                        &yes,
                        sizeof(yes)) < 0)
        {
            ::close(fd_);
            fd_ = -1;
            return false;
        }

        sockaddr_in addr{};

        addr.sin_family = AF_INET;
        addr.sin_port = htons(port);
        addr.sin_addr.s_addr = INADDR_ANY;

        if(::bind(fd_,
                  reinterpret_cast<sockaddr*>(&addr),
                  sizeof(addr)) < 0)
        {
            ::close(fd_);
            fd_ = -1;
            return false;
        }

        return true;
    }


    bool setBroadcastEnabled(bool enabled) override
    {
        int value = enabled ? 1 : 0;
        return ::setsockopt(fd_, SOL_SOCKET, SO_BROADCAST,
                            &value, sizeof(value)) == 0;
    }

    bool setReceiveTimeoutMilliseconds(int milliseconds) override
    {
        if(fd_ < 0 || milliseconds < 0)
            return false;
        timeval timeout{};
        timeout.tv_sec = milliseconds / 1000;
        timeout.tv_usec = (milliseconds % 1000) * 1000;
        return ::setsockopt(fd_, SOL_SOCKET, SO_RCVTIMEO,
                            &timeout, sizeof(timeout)) == 0;
    }

    int sendTo(const uint8_t* data, std::size_t size,
               const char* address, uint16_t port) override
    {
        sockaddr_in destination{};
        destination.sin_family = AF_INET;
        destination.sin_port = htons(port);

        if(::inet_pton(AF_INET, address, &destination.sin_addr) != 1)
            return -1;

        return static_cast<int>(::sendto(
            fd_, data, size, 0,
            reinterpret_cast<sockaddr*>(&destination),
            sizeof(destination)));
    }

    int receiveFrom(uint8_t* data, std::size_t size,
                    char* address, std::size_t addressSize,
                    uint16_t& port) override
    {
        sockaddr_in source{};
        socklen_t sourceLen = sizeof(source);

        int n = static_cast<int>(::recvfrom(
            fd_, data, size, 0,
            reinterpret_cast<sockaddr*>(&source),
            &sourceLen));

        if(n < 0)
            return n;

        if(address != nullptr && addressSize > 0)
        {
            ::inet_ntop(AF_INET, &source.sin_addr,
                        address, addressSize);
        }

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
    return new LinuxTcpSocket(fd);
}

IUdpSocket* createUdpSocket()
{
    return new LinuxUdpSocket();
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
