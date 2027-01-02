/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file RespClient.h
 * @brief DBLayer internal: a small Redis client (RESP2) on the OSAL socket API,
 *        so the archiver needs no hiredis.
 *
 * Commands are sent as arrays of binary-safe bulk strings and may be pipelined.
 * No TLS (use a trusted network or a tunnel), no Sentinel or Cluster
 * redirection.
 */
#ifndef PARAS_RESPCLIENT_H
#define PARAS_RESPCLIENT_H

#include "../Common/DBNet.h"

#include <string>
#include <vector>

namespace paras {
namespace db {

/** @brief A Redis reply (RESP2). */
struct RespReply
{
    /** @brief The reply type. */
    enum Type { NIL, STATUS, ERROR, INTEGER, BULK, ARRAY };
    Type type;
    std::string text;              ///< STATUS, ERROR, BULK
    long long integer;             ///< INTEGER
    std::vector<RespReply> items;  ///< ARRAY
    /** @brief A nil reply. */
    RespReply() : type(NIL), text(), integer(0), items() {}
    /** @brief True for an error reply. */
    bool isError() const { return type == ERROR; }
};

typedef std::vector<std::string> RespCommand;

/** @brief A minimal Redis client: sends commands, reads RESP replies. */
class RespClient
{
public:
    bool connect(const std::string& host, uint16_t port, int timeoutMs, std::string& error);
    /** @brief Close the connection. */
    void close() { net_.close(); }
    /** @brief True while connected. */
    bool isOpen() const { return net_.isOpen(); }

    /**
     * @brief One command; false on a connection failure (a Redis error reply is
     *        a successful call with reply.isError()).
     */
    bool call(const RespCommand& command, RespReply& reply, std::string& error);
    /** @brief Several commands in one round trip; one reply per command. */
    bool pipeline(const std::vector<RespCommand>& commands, std::vector<RespReply>& replies, std::string& error);

private:
    static void encode(std::string& out, const RespCommand& command);
    bool readReply(RespReply& reply, std::string& error, int depth = 0);
    NetConnection net_;
};

} // namespace db
} // namespace paras

#endif
