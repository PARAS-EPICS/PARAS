/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file PgClient.h
 * @brief DBLayer internal: a small PostgreSQL client (frontend/backend protocol
 *        3.0, PostgreSQL 10 or newer) on the OSAL socket API, so the archiver
 *        needs no libpq.
 *
 * Supported: TCP connections, authentication trust, password (clear text),
 * md5 and SCRAM-SHA-256 (the default since PostgreSQL 14), and the simple
 * query protocol with results in text format. Not supported: TLS (use a
 * trusted network, a Unix-socket proxy or an SSH/stunnel tunnel; the server
 * must allow non-SSL connections for this host in pg_hba.conf), COPY,
 * notifications, Unix-domain sockets.
 */
#ifndef PARAS_PGCLIENT_H
#define PARAS_PGCLIENT_H

#include "../Common/DBNet.h"

#include <string>
#include <vector>

namespace paras {
namespace db {

/** @brief The rows of a query, as text. */
struct PgResult
{
    std::vector<std::string> columns;
    std::vector<std::vector<std::string> > rows;
    std::vector<std::vector<bool> > nulls;
    std::string command;          ///< "INSERT 0 12", "SELECT 3", ...
};

/**
 * @brief A minimal PostgreSQL client (protocol 3, simple query,
 *        cleartext/MD5/SCRAM-SHA-256 authentication).
 */
class PgClient
{
public:
    /** @brief Not connected. */
    PgClient() : net_(), serverVersion_() {}

    bool connect(const std::string& host, uint16_t port, const std::string& user, const std::string& password,
                 const std::string& database, int timeoutMs, std::string& error);
    /** @brief Close the connection. */
    void close() { net_.close(); }
    /** @brief True while connected. */
    bool isOpen() const { return net_.isOpen(); }

    /**
     * @brief Run one or more SQL statements (one transaction unless they
     *        contain BEGIN/COMMIT).
     *
     * Results of statements that return rows are added to `results`. False with
     * the server's message on any error.
     */
    bool query(const std::string& sql, std::vector<PgResult>& results, std::string& error);
    bool exec(const std::string& sql, std::string& error);
    /** @brief The server_version the server reported. */
    const std::string& serverVersion() const { return serverVersion_; }

    /** @brief SQL literal E'...' for any text (NUL characters are dropped). */
    static std::string literal(const std::string& text);
    /**
     * @brief "identifier" (schema.table: each part quoted).
     *
     * False if not a plain name.
     */
    static bool identifier(const std::string& name, std::string& quoted);

private:
    bool readMessage(char& type, std::string& body, std::string& error);
    bool sendMessage(char type, const std::string& body, std::string& error);
    bool authenticate(const std::string& user, const std::string& password, std::string& error);
    bool scram(const std::string& password, const std::string& mechanisms, std::string& error);
    static std::string errorText(const std::string& body);

    NetConnection net_;
    std::string serverVersion_;
};

} // namespace db
} // namespace paras

#endif
