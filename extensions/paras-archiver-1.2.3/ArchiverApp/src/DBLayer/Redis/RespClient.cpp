// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file RespClient.cpp
 * @brief DBLayer internal: Redis RESP2 client.
 *
 * See RespClient.h.
 */
#include "RespClient.h"

#include <cstdlib>

namespace paras {
namespace db {

/**
 * @brief Connect to `host`:`port`.
 *
 * @return false with `error`
 */
bool RespClient::connect(const std::string& host, uint16_t port, int timeoutMs, std::string& error)
{
    if(!net_.open(host, port, timeoutMs, error))
    {
        error = "Redis: " + error;
        return false;
    }
    return true;
}

/**
 * @brief RESP, the Redis protocol: a command is an array of "bulk strings",
 *   *\<count>\\r\\n  then for each word  $\<length>\\r\\n\<bytes>\\r\\n
 * Lengths are given, so a word may hold any bytes (binary waveforms too).
 */
void RespClient::encode(std::string& out, const RespCommand& command)
{
    out += '*';
    out += std::to_string(command.size());
    out += "\r\n";
    for(std::size_t i = 0; i < command.size(); ++i)
    {
        out += '$';
        out += std::to_string(command[i].size());
        out += "\r\n";
        out += command[i];
        out += "\r\n";
    }
}

/**
 * @brief A reply starts with a type character: + simple string, - error, :
 *        integer, $ bulk string, * array (whose elements are replies again,
 *        hence the recursion; `depth` stops a malicious nesting).
 */
bool RespClient::readReply(RespReply& reply, std::string& error, int depth)
{
    if(depth > 16)
    {
        error = "Redis: reply nested too deeply";
        net_.close();
        return false;
    }
    std::string line;
    if(!net_.readLine(line, error))
    {
        error = "Redis: " + error;
        return false;
    }
    if(line.empty())
    {
        error = "Redis: empty reply line";
        net_.close();
        return false;
    }
    reply = RespReply();
    const char kind = line[0];
    const std::string rest = line.substr(1);
    switch(kind)
    {
    case '+': reply.type = RespReply::STATUS; reply.text = rest; return true;
    case '-': reply.type = RespReply::ERROR; reply.text = rest; return true;
    case ':': reply.type = RespReply::INTEGER; reply.integer = std::strtoll(rest.c_str(), 0, 10); return true;
    case '$':
    {
        const long long n = std::strtoll(rest.c_str(), 0, 10);
        if(n < 0)
            return true;                                    // nil
        reply.type = RespReply::BULK;
        std::string data;
        if(!net_.readExact(static_cast<std::size_t>(n) + 2, data, error))
        {
            error = "Redis: " + error;
            return false;
        }
        reply.text.assign(data, 0, static_cast<std::size_t>(n));
        return true;
    }
    case '*':
    {
        const long long n = std::strtoll(rest.c_str(), 0, 10);
        if(n < 0)
            return true;                                    // nil array
        reply.type = RespReply::ARRAY;
        reply.items.resize(static_cast<std::size_t>(n));
        for(long long i = 0; i < n; ++i)
            if(!readReply(reply.items[static_cast<std::size_t>(i)], error, depth + 1))
                return false;
        return true;
    }
    default:
        error = "Redis: unexpected reply type '" + std::string(1, kind) + "' (RESP3 is not supported)";
        net_.close();
        return false;
    }
}

bool RespClient::call(const RespCommand& command, RespReply& reply, std::string& error)
{
    std::string out;
    encode(out, command);
    if(!net_.sendAll(out, error))
    {
        error = "Redis: " + error;
        return false;
    }
    return readReply(reply, error);
}

bool RespClient::pipeline(const std::vector<RespCommand>& commands, std::vector<RespReply>& replies, std::string& error)
{
    std::string out;
    for(std::size_t i = 0; i < commands.size(); ++i)
        encode(out, commands[i]);
    if(!net_.sendAll(out, error))
    {
        error = "Redis: " + error;
        return false;
    }
    replies.assign(commands.size(), RespReply());
    for(std::size_t i = 0; i < commands.size(); ++i)
        if(!readReply(replies[i], error))
            return false;
    return true;
}

} // namespace db
} // namespace paras
