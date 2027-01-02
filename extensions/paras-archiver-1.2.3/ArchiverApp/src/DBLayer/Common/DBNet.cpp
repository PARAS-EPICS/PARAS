// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file DBNet.cpp
 * @brief DBLayer internal: URIs and buffered OSAL TCP connections.
 *
 * See DBNet.h.
 */
#include "DBNet.h"
#include "OSALSocket.h"

#include <cstdlib>
#include <cstring>

namespace paras {
namespace db {

namespace {

/** @brief `s` with its %XX escapes decoded. */
std::string percentDecode(const std::string& s)
{
    std::string out;
    for(std::size_t i = 0; i < s.size(); ++i)
    {
        if(s[i] == '%' && i + 2 < s.size())
        {
            const std::string hex = s.substr(i + 1, 2);
            char* end = 0;
            const long v = std::strtol(hex.c_str(), &end, 16);
            if(end == hex.c_str() + 2)
            {
                out += static_cast<char>(v);
                i += 2;
                continue;
            }
        }
        out += s[i];
    }
    return out;
}

} // namespace

/**
 * @brief "postgresql://user:password@host:5432/db" -> its parts.
 *
 * Percent-encoded characters (%40 for @) are decoded, so a password may contain
 * anything.
 */
bool parseUri(const std::string& text, Uri& uri, std::string& error)
{
    uri = Uri();
    const std::size_t colon = text.find("://");
    if(colon == std::string::npos || colon == 0)
    {
        error = "URI '" + redactUri(text) + "' has no scheme (scheme://host)";
        return false;
    }
    uri.scheme = text.substr(0, colon);
    std::string rest = text.substr(colon + 3);
    std::string query;
    const std::size_t q = rest.find('?');
    if(q != std::string::npos)
    {
        query = rest.substr(q + 1);
        rest.erase(q);
    }
    const std::size_t slash = rest.find('/');
    std::string authority = rest.substr(0, slash);
    if(slash != std::string::npos)
        uri.path = percentDecode(rest.substr(slash + 1));
    const std::size_t at = authority.rfind('@');
    if(at != std::string::npos)
    {
        const std::string userinfo = authority.substr(0, at);
        authority.erase(0, at + 1);
        const std::size_t c = userinfo.find(':');
        uri.user = percentDecode(userinfo.substr(0, c));
        if(c != std::string::npos)
        {
            uri.password = percentDecode(userinfo.substr(c + 1));
            uri.hasPassword = true;
        }
    }
    const std::size_t pc = authority.rfind(':');
    if(pc != std::string::npos && authority.find(']') == std::string::npos)
    {
        const std::string port = authority.substr(pc + 1);
        authority.erase(pc);
        char* end = 0;
        const long p = std::strtol(port.c_str(), &end, 10);
        if(port.empty() || *end != '\0' || p <= 0 || p > 65535)
        {
            error = "URI '" + redactUri(text) + "': port must be 1..65535";
            return false;
        }
        uri.port = static_cast<uint16_t>(p);
    }
    uri.host = authority.empty() ? "localhost" : authority;
    std::size_t start = 0;
    while(start < query.size())
    {
        std::size_t amp = query.find('&', start);
        if(amp == std::string::npos)
            amp = query.size();
        const std::string item = query.substr(start, amp - start);
        const std::size_t eq = item.find('=');
        if(!item.empty())
            uri.query[percentDecode(item.substr(0, eq))] =
                eq == std::string::npos ? std::string() : percentDecode(item.substr(eq + 1));
        start = amp + 1;
    }
    return true;
}

/** @brief The URI with its password replaced, for log messages. */
std::string redactUri(const std::string& text)
{
    const std::size_t colon = text.find("://");
    if(colon == std::string::npos)
        return text;
    const std::size_t at = text.find('@', colon + 3);
    const std::size_t slash = text.find('/', colon + 3);
    if(at == std::string::npos || (slash != std::string::npos && slash < at))
        return text;
    const std::size_t pc = text.find(':', colon + 3);
    if(pc == std::string::npos || pc > at)
        return text;
    return text.substr(0, pc + 1) + "***" + text.substr(at);
}

/**
 * @brief A TCP connection with a receive buffer, built on the OSAL socket API,
 *        so the database clients (PostgreSQL, Redis) need no client library and
 *        build wherever PARAS has an OSAL.
 */
NetConnection::NetConnection() : socket_(0), buffer_(), position_(0), timeoutMs_(10000) {}

/** @brief Closes the connection. */
NetConnection::~NetConnection()
{
    close();
}

/**
 * @brief Connect to `host`:`port` within `timeoutMs`.
 *
 * @return false with `error`
 */
bool NetConnection::open(const std::string& host, uint16_t port, int timeoutMs, std::string& error)
{
    close();
    timeoutMs_ = timeoutMs;
    pva::osal::ITcpSocket* s = pva::osal::createTcpSocket();
    if(s == 0)
    {
        error = "cannot create a socket";
        return false;
    }
    if(!s->connect(host.c_str(), port, timeoutMs))
    {
        delete s;
        error = "cannot connect to " + host + ":" + std::to_string(port);
        return false;
    }
    s->setSendTimeoutMilliseconds(timeoutMs);
    socket_ = s;
    buffer_.clear();
    position_ = 0;
    return true;
}

/** @brief Close the connection (harmless if closed). */
void NetConnection::close()
{
    if(socket_ != 0)
    {
        socket_->close();
        delete socket_;
        socket_ = 0;
    }
    buffer_.clear();
    position_ = 0;
}

/**
 * @brief Send all of `data`.
 *
 * @return false with `error` (the connection is then closed)
 */
bool NetConnection::sendAll(const std::string& data, std::string& error)
{
    if(socket_ == 0)
    {
        error = "not connected";
        return false;
    }
    std::size_t sent = 0;
    while(sent < data.size())
    {
        const int n = socket_->send(reinterpret_cast<const uint8_t*>(data.data()) + sent, data.size() - sent);
        if(n <= 0)
        {
            error = "connection lost while sending";
            close();
            return false;
        }
        sent += static_cast<std::size_t>(n);
    }
    return true;
}

/**
 * @brief Read whatever arrived (up to 64 KiB) into the buffer, waiting at most
 *        the timeout.
 *
 * Consumed bytes are dropped from the front now and then, so the buffer does
 * not grow forever.
 */
bool NetConnection::fill(std::string& error)
{
    if(socket_ == 0)
    {
        error = "not connected";
        return false;
    }
    if(position_ > 0 && position_ == buffer_.size())
    {
        buffer_.clear();
        position_ = 0;
    }
    else if(position_ > 65536)
    {
        buffer_.erase(0, position_);
        position_ = 0;
    }
    uint8_t chunk[65536];
    const int n = socket_->receiveFor(chunk, sizeof chunk, timeoutMs_);
    if(n == 0)
    {
        error = "no reply within " + std::to_string(timeoutMs_ / 1000.0).substr(0, 5) + " s";
        close();
        return false;
    }
    if(n < 0)
    {
        error = "connection closed by the server";
        close();
        return false;
    }
    buffer_.append(reinterpret_cast<const char*>(chunk), static_cast<std::size_t>(n));
    return true;
}

/**
 * @brief Database protocols send messages of known length: read exactly n
 *        bytes, filling the buffer as often as needed.
 */
bool NetConnection::readExact(std::size_t n, std::string& out, std::string& error)
{
    while(buffer_.size() - position_ < n)
        if(!fill(error))
            return false;
    out.append(buffer_, position_, n);
    position_ += n;
    return true;
}

bool NetConnection::readLine(std::string& line, std::string& error)
{
    while(true)
    {
        const std::size_t end = buffer_.find("\r\n", position_);
        if(end != std::string::npos)
        {
            line.assign(buffer_, position_, end - position_);
            position_ = end + 2;
            return true;
        }
        if(!fill(error))
            return false;
    }
}

} // namespace db
} // namespace paras
