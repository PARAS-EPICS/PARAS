/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file DBNet.h
 * @brief DBLayer internal: database URIs and a buffered TCP connection on the
 *        OSAL socket API, shared by the PostgreSQL and Redis clients.
 */
#ifndef PARAS_DBNET_H
#define PARAS_DBNET_H

#include <cstdint>
#include <map>
#include <memory>
#include <string>

namespace pva { namespace osal { class ITcpSocket; } }

namespace paras {
namespace db {

/**
 * @brief scheme://[user[:password]@]host[:port][/path][?key=value&...] (%XX
 *        escapes in user, password and path are decoded).
 */
struct Uri
{
    std::string scheme;
    std::string user;
    std::string password;
    bool hasPassword;
    std::string host;
    uint16_t port;
    std::string path;            ///< without the leading '/'
    std::map<std::string, std::string> query;
    /** @brief An empty URI. */
    Uri() : scheme(), user(), password(), hasPassword(false), host(), port(0), path(), query() {}
};

bool parseUri(const std::string& text, Uri& uri, std::string& error);
/** @brief The URI for messages, with the password replaced by "***". */
std::string redactUri(const std::string& text);

/** @brief Blocking TCP connection with timeouts (OSAL ITcpSocket). */
class NetConnection
{
public:
    NetConnection();
    ~NetConnection();

    bool open(const std::string& host, uint16_t port, int timeoutMs, std::string& error);
    void close();
    /** @brief True while connected. */
    bool isOpen() const { return socket_ != 0; }

    bool sendAll(const std::string& data, std::string& error);
    /** @brief Exactly `n` bytes (appended to `out`) within the timeout. */
    bool readExact(std::size_t n, std::string& out, std::string& error);
    /** @brief Up to and including "\\r\\n" (returned without it). */
    bool readLine(std::string& line, std::string& error);
    /** @brief The timeout of later reads and writes. */
    void setTimeoutMs(int ms) { timeoutMs_ = ms; }

private:
    bool fill(std::string& error);
    pva::osal::ITcpSocket* socket_;
    std::string buffer_;
    std::size_t position_;
    int timeoutMs_;
    NetConnection(const NetConnection&);
    NetConnection& operator=(const NetConnection&);
};

} // namespace db
} // namespace paras

#endif
