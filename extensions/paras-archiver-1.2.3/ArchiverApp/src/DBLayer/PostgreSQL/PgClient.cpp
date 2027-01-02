// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file PgClient.cpp
 * @brief DBLayer internal: PostgreSQL protocol 3.0 client.
 *
 * See PgClient.h.
 *
 * Every message after start-up is: type byte, int32 length (including
 * itself, big-endian), body. Reference: PostgreSQL documentation, chapter
 * "Frontend/Backend Protocol".
 */
#include "PgClient.h"
#include "../Common/DBCrypto.h"

#include <cctype>
#include <cstdlib>
#include <cstring>

namespace paras {
namespace db {

namespace {

/**
 * @brief The PostgreSQL wire protocol (version 3) is binary messages: a type
 *        byte, a 32-bit big-endian length, then the body.
 *
 * These helpers write and read its integers (big-endian, "network order") and
 * strings (NUL-ended).
 */
void putInt32(std::string& out, uint32_t v)
{
    out += static_cast<char>((v >> 24) & 0xff);
    out += static_cast<char>((v >> 16) & 0xff);
    out += static_cast<char>((v >> 8) & 0xff);
    out += static_cast<char>(v & 0xff);
}

/** @brief A big-endian 32-bit value at `at`. */
uint32_t getInt32(const std::string& s, std::size_t at)
{
    return (static_cast<uint32_t>(static_cast<unsigned char>(s[at])) << 24) |
           (static_cast<uint32_t>(static_cast<unsigned char>(s[at + 1])) << 16) |
           (static_cast<uint32_t>(static_cast<unsigned char>(s[at + 2])) << 8) |
           static_cast<uint32_t>(static_cast<unsigned char>(s[at + 3]));
}

/** @brief A big-endian 16-bit value at `at`. */
uint16_t getInt16(const std::string& s, std::size_t at)
{
    return static_cast<uint16_t>((static_cast<unsigned char>(s[at]) << 8) | static_cast<unsigned char>(s[at + 1]));
}

/** @brief Append `s` and its terminating NUL. */
void putCString(std::string& out, const std::string& s)
{
    out += s;
    out += '\0';
}

/** @brief Next NUL-terminated string at `at`; advances `at`. */
std::string getCString(const std::string& s, std::size_t& at)
{
    const std::size_t end = s.find('\0', at);
    if(end == std::string::npos)
    {
        const std::string r = s.substr(at);
        at = s.size();
        return r;
    }
    const std::string r = s.substr(at, end - at);
    at = end + 1;
    return r;
}

/** @brief "r=...,s=...,i=..." -> value of `key`. */
std::string scramAttribute(const std::string& message, char key)
{
    std::size_t start = 0;
    while(start < message.size())
    {
        std::size_t comma = message.find(',', start);
        if(comma == std::string::npos)
            comma = message.size();
        if(comma - start >= 2 && message[start] == key && message[start + 1] == '=')
            return message.substr(start + 2, comma - start - 2);
        start = comma + 1;
    }
    return std::string();
}

} // namespace

/**
 * @brief Quote a value for SQL: '...' with every ' doubled.
 *
 * Values put into SQL text must always go through this, or a PV name with a
 * quote in it could change the statement (SQL injection).
 */
std::string PgClient::literal(const std::string& text)
{
    std::string out = "E'";
    out.reserve(text.size() + 4);
    for(std::size_t i = 0; i < text.size(); ++i)
    {
        const char c = text[i];
        if(c == '\0')
            continue;
        if(c == '\'' || c == '\\')
            out += c;
        out += c;
    }
    out += '\'';
    return out;
}

/**
 * @brief A table name: letters, digits and _ only (an optional schema.), quoted
 *        with "...".
 *
 * Anything else is refused.
 */
bool PgClient::identifier(const std::string& name, std::string& quoted)
{
    quoted.clear();
    std::size_t start = 0;
    while(true)
    {
        const std::size_t dot = name.find('.', start);
        const std::string part = name.substr(start, dot == std::string::npos ? std::string::npos : dot - start);
        if(part.empty() || part.size() > 63 || !(std::isalpha(static_cast<unsigned char>(part[0])) || part[0] == '_'))
            return false;
        for(std::size_t i = 0; i < part.size(); ++i)
            if(!(std::isalnum(static_cast<unsigned char>(part[i])) || part[i] == '_'))
                return false;
        if(!quoted.empty())
            quoted += '.';
        quoted += '"' + part + '"';
        if(dot == std::string::npos)
            return true;
        start = dot + 1;
    }
}

/**
 * @brief An ErrorResponse body as text (severity, code, message, detail, hint).
 */
std::string PgClient::errorText(const std::string& body)
{
    std::string severity, code, message, detail, hint;
    std::size_t at = 0;
    while(at < body.size() && body[at] != '\0')
    {
        const char field = body[at++];
        const std::string value = getCString(body, at);
        switch(field)
        {
        case 'S': severity = value; break;
        case 'C': code = value; break;
        case 'M': message = value; break;
        case 'D': detail = value; break;
        case 'H': hint = value; break;
        default: break;
        }
    }
    std::string out = "PostgreSQL " + (severity.empty() ? std::string("ERROR") : severity) + " " + code + ": " + message;
    if(!detail.empty())
        out += " (" + detail + ")";
    if(!hint.empty())
        out += " hint: " + hint;
    return out;
}

/** @brief Send one protocol message (type, length, body). */
bool PgClient::sendMessage(char type, const std::string& body, std::string& error)
{
    std::string m;
    m += type;
    putInt32(m, static_cast<uint32_t>(body.size() + 4));
    m += body;
    return net_.sendAll(m, error);
}

/**
 * @brief Read one protocol message.
 *
 * @return false with `error`
 */
bool PgClient::readMessage(char& type, std::string& body, std::string& error)
{
    std::string head;
    if(!net_.readExact(5, head, error))
        return false;
    type = head[0];
    const uint32_t length = getInt32(head, 1);
    if(length < 4 || length > 0x40000000u)
    {
        error = "PostgreSQL: bad message length";
        net_.close();
        return false;
    }
    body.clear();
    return net_.readExact(length - 4, body, error);
}

/**
 * @brief Connect: TCP, the startup message (protocol version, user, database),
 *        authentication, then settings. extra_float_digits = 3 makes the server
 *        send doubles with every digit, so values read back exactly as stored.
 */
bool PgClient::connect(const std::string& host, uint16_t port, const std::string& user, const std::string& password,
                       const std::string& database, int timeoutMs, std::string& error)
{
    serverVersion_.clear();
    if(!net_.open(host, port, timeoutMs, error))
    {
        error = "PostgreSQL: " + error;
        return false;
    }
    std::string body;
    putInt32(body, 196608);                  // protocol 3.0
    putCString(body, "user");
    putCString(body, user);
    putCString(body, "database");
    putCString(body, database);
    putCString(body, "application_name");
    putCString(body, "paras-archiver");
    putCString(body, "client_encoding");
    putCString(body, "UTF8");
    body += '\0';
    std::string startup;
    putInt32(startup, static_cast<uint32_t>(body.size() + 4));
    startup += body;
    if(!net_.sendAll(startup, error) || !authenticate(user, password, error))
    {
        net_.close();
        return false;
    }
    /* Shortest exact float text on every version (PostgreSQL 12+ does it by default). */
    if(!exec("SET extra_float_digits = 3", error))
    {
        net_.close();
        return false;
    }
    return true;
}

/**
 * @brief The server says which method it wants (trust, clear text, MD5 or
 *        SCRAM-SHA-256) and the client answers accordingly.
 */
bool PgClient::authenticate(const std::string& user, const std::string& password, std::string& error)
{
    while(true)
    {
        char type;
        std::string body;
        if(!readMessage(type, body, error))
        {
            error = "PostgreSQL login: " + error;
            return false;
        }
        if(type == 'E')
        {
            error = errorText(body);
            return false;
        }
        if(type == 'R')
        {
            if(body.size() < 4)
            {
                error = "PostgreSQL login: bad authentication request";
                return false;
            }
            const uint32_t code = getInt32(body, 0);
            if(code == 0)
                continue;                                    // AuthenticationOk
            if(code == 3)                                    // clear-text password
            {
                std::string m;
                putCString(m, password);
                if(!sendMessage('p', m, error))
                    return false;
                continue;
            }
            if(code == 5 && body.size() >= 8)                // md5(md5(password + user) + salt)
            {
                const std::string salt = body.substr(4, 4);
                std::string m;
                putCString(m, "md5" + crypto::md5Hex(crypto::md5Hex(password + user) + salt));
                if(!sendMessage('p', m, error))
                    return false;
                continue;
            }
            if(code == 10)                                   // SASL
            {
                if(!scram(password, body.substr(4), error))
                    return false;
                continue;
            }
            error = "PostgreSQL login: authentication method " + std::to_string(code) +
                    " is not supported (use scram-sha-256, md5, password or trust in pg_hba.conf)";
            return false;
        }
        if(type == 'S')                                      // ParameterStatus
        {
            std::size_t at = 0;
            const std::string name = getCString(body, at);
            const std::string value = getCString(body, at);
            if(name == "server_version")
                serverVersion_ = value;
            continue;
        }
        if(type == 'Z')
            return true;                                     // ReadyForQuery
        /* BackendKeyData ('K'), NoticeResponse ('N'), ...: not needed. */
    }
}

/**
 * @brief SCRAM-SHA-256 (RFC 5802/7677): client and server exchange nonces, the
 *        client proves it knows the password without sending it, and checks the
 *        server's signature in return, so it also knows it talks to the real
 *        server.
 */
bool PgClient::scram(const std::string& password, const std::string& mechanisms, std::string& error)
{
    bool offered = false;
    std::size_t at = 0;
    while(at < mechanisms.size())
    {
        const std::string m = getCString(mechanisms, at);
        if(m.empty())
            break;
        if(m == "SCRAM-SHA-256")
            offered = true;
    }
    if(!offered)
    {
        error = "PostgreSQL login: the server offers no SCRAM-SHA-256 (only channel binding?)";
        return false;
    }
    const std::string clientNonce = crypto::base64Encode(crypto::randomBytes(18));
    const std::string clientFirstBare = "n=,r=" + clientNonce;
    const std::string clientFirst = "n,," + clientFirstBare;
    std::string m;
    putCString(m, "SCRAM-SHA-256");
    putInt32(m, static_cast<uint32_t>(clientFirst.size()));
    m += clientFirst;
    if(!sendMessage('p', m, error))
        return false;

    char type;
    std::string body;
    if(!readMessage(type, body, error))
        return false;
    if(type == 'E')
    {
        error = errorText(body);
        return false;
    }
    if(type != 'R' || body.size() < 4 || getInt32(body, 0) != 11)
    {
        error = "PostgreSQL login: unexpected SCRAM reply";
        return false;
    }
    const std::string serverFirst = body.substr(4);
    const std::string nonce = scramAttribute(serverFirst, 'r');
    const std::string saltText = scramAttribute(serverFirst, 's');
    const long iterations = std::strtol(scramAttribute(serverFirst, 'i').c_str(), 0, 10);
    std::string salt;
    if(nonce.compare(0, clientNonce.size(), clientNonce) != 0 || !crypto::base64Decode(saltText, salt) ||
       iterations < 1 || iterations > 10000000)
    {
        error = "PostgreSQL login: invalid SCRAM server message";
        return false;
    }
    const std::string salted = crypto::pbkdf2Sha256(password, salt, static_cast<unsigned>(iterations));
    const std::string clientKey = crypto::hmacSha256(salted, "Client Key");
    const std::string storedKey = crypto::sha256(clientKey);
    const std::string finalWithoutProof = "c=biws,r=" + nonce;
    const std::string authMessage = clientFirstBare + "," + serverFirst + "," + finalWithoutProof;
    const std::string signature = crypto::hmacSha256(storedKey, authMessage);
    std::string proof = clientKey;
    for(std::size_t i = 0; i < proof.size(); ++i)
        proof[i] = static_cast<char>(proof[i] ^ signature[i]);
    const std::string clientFinal = finalWithoutProof + ",p=" + crypto::base64Encode(proof);
    if(!sendMessage('p', clientFinal, error))
        return false;

    if(!readMessage(type, body, error))
        return false;
    if(type == 'E')
    {
        error = errorText(body);
        return false;
    }
    if(type != 'R' || body.size() < 4 || getInt32(body, 0) != 12)
    {
        error = "PostgreSQL login: unexpected SCRAM final reply";
        return false;
    }
    const std::string serverKey = crypto::hmacSha256(salted, "Server Key");
    const std::string expected = crypto::base64Encode(crypto::hmacSha256(serverKey, authMessage));
    if(scramAttribute(body.substr(4), 'v') != expected)
    {
        error = "PostgreSQL login: the server's SCRAM signature is wrong (not the server you configured?)";
        return false;
    }
    return true;
}

/**
 * @brief The "simple query" protocol: one 'Q' message with the SQL text; the
 *        server answers with row descriptions, data rows and a final
 *        ReadyForQuery.
 *
 * All statements in one message are one transaction.
 */
bool PgClient::query(const std::string& sql, std::vector<PgResult>& results, std::string& error)
{
    if(!net_.isOpen())
    {
        error = "PostgreSQL: not connected";
        return false;
    }
    std::string m;
    putCString(m, sql);
    if(!sendMessage('Q', m, error))
    {
        error = "PostgreSQL: " + error;
        return false;
    }
    std::string failure;
    PgResult current;
    bool haveRows = false;
    while(true)
    {
        char type;
        std::string body;
        if(!readMessage(type, body, error))
        {
            error = "PostgreSQL: " + error;
            return false;
        }
        switch(type)
        {
        case 'T':                                            // RowDescription
        {
            current = PgResult();
            haveRows = true;
            const uint16_t n = getInt16(body, 0);
            std::size_t at = 2;
            for(uint16_t i = 0; i < n && at < body.size(); ++i)
            {
                current.columns.push_back(getCString(body, at));
                at += 18;                                    // table oid .. format code
            }
            break;
        }
        case 'D':                                            // DataRow
        {
            const uint16_t n = getInt16(body, 0);
            std::size_t at = 2;
            std::vector<std::string> row;
            std::vector<bool> nulls;
            row.reserve(n);
            for(uint16_t i = 0; i < n; ++i)
            {
                const int32_t len = static_cast<int32_t>(getInt32(body, at));
                at += 4;
                if(len < 0)
                {
                    row.push_back(std::string());
                    nulls.push_back(true);
                }
                else
                {
                    row.push_back(body.substr(at, static_cast<std::size_t>(len)));
                    nulls.push_back(false);
                    at += static_cast<std::size_t>(len);
                }
            }
            current.rows.push_back(row);
            current.nulls.push_back(nulls);
            break;
        }
        case 'C':                                            // CommandComplete
        {
            std::size_t at = 0;
            current.command = getCString(body, at);
            if(haveRows)
                results.push_back(current);
            current = PgResult();
            haveRows = false;
            break;
        }
        case 'E':
            failure = errorText(body);
            break;
        case 'Z':                                            // ReadyForQuery: done
            if(!failure.empty())
            {
                error = failure;
                return false;
            }
            return true;
        default:                                             // 'I' empty, 'N' notice, 'S' parameter
            break;
        }
    }
}

/** @brief Run `sql` and ignore the rows. */
bool PgClient::exec(const std::string& sql, std::string& error)
{
    std::vector<PgResult> ignored;
    return query(sql, ignored, error);
}

} // namespace db
} // namespace paras
