/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_STREAM_PARSE_H
#define PARAS_STREAM_PARSE_H
/**
 * @file StreamParse.h
 * @brief Internal to the StreamDevice parser (StreamParse.cpp,
 *        StreamProtocol.cpp): reading the text of a protocol file.
 *
 * Not for device support or records; they use StreamProtocol.h.
 */
#include "StreamProtocol.h"

#include <string>
#include <vector>

namespace paras {
namespace stream {
namespace parse {

/**
 * @brief Walks protocol text: skips spaces and '#' comments, counts lines for
 *        error messages, and cuts out words, quoted strings, { blocks } and
 *        statements up to ';'.
 */
struct Lexer
{
    const std::string& s;
    std::size_t at = 0;
    int line = 1;

    /** @brief A lexer over `text`. */
    explicit Lexer(const std::string& text) : s(text) {}

    void skipSpace();
    bool end();
    char peek();
    /** @brief Consume `c` if it comes next. */
    bool accept(char c);
    /**
     * @brief A name: letters, digits and '_', optionally after '@' (handlers).
     */
    std::string word();
    /**
     * @brief A quoted string at the cursor, escapes left in, quotes removed.
     */
    bool quoted(std::string& out, std::string& error);
    /** @brief The text up to the matching '}' (the '{' already consumed). */
    bool block(std::string& out, std::string& error);
    /** @brief The text up to ';' (consumed, not returned). */
    bool statement(std::string& out, std::string& error);
};

/**
 * @brief One escape in a quoted string; s[i] is the '\\'.
 *
 * Appends the byte to `out` and leaves i on the escape's last character.
 */
bool escape(const std::string& s, std::size_t& i, std::string& out, std::string& error);

/**
 * @brief A string expression: quoted strings, byte constants (CR, LF, ...) and
 *        byte numbers (13, 0x0D), separated by spaces or commas.
 *
 * With `formats` (out and in commands) a '%' starts a format; otherwise
 * (terminators) everything is literal. Adjacent literals become one Item.
 */
bool parseExpression(const std::string& text, bool formats, std::vector<Item>& items, std::string& error);

/** @brief A number of milliseconds (0 .. 10^9), spaces allowed. */
bool parseInt(const std::string& text, int& out);

std::string trim(const std::string& s);

} // namespace parse
} // namespace stream
} // namespace paras

#endif
