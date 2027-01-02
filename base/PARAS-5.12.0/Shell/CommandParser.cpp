// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file CommandParser.cpp
 * @brief Splits an interactive shell line into words: spaces separate, 'single'
 *        or "double" quotes keep a word together, and a backslash takes the
 *        next character literally.
 */
#include "CommandParser.h"
#include <cctype>

namespace paras {
namespace shell {

/**
 * @brief Split a shell line into words at whitespace; quotes group words and a
 *        backslash escapes the next character.
 *
 * An unclosed quote or a trailing backslash is an error.
 */
bool parseCommandLine(const std::string& line,
                      std::vector<std::string>& arguments,
                      std::string& error)
{
    arguments.clear();
    error.clear();
    std::string token;
    char quote = 0;
    bool escaped = false;
    bool tokenStarted = false;

    for(std::string::const_iterator it = line.begin(); it != line.end(); ++it)
    {
        const char ch = *it;
        if(escaped) { token += ch; escaped = false; tokenStarted = true; continue; }
        if(ch == '\\') { escaped = true; tokenStarted = true; continue; }
        if(quote != 0)
        {
            if(ch == quote) quote = 0;
            else token += ch;
            tokenStarted = true;
            continue;
        }
        if(ch == '\'' || ch == '"') { quote = ch; tokenStarted = true; continue; }
        if(std::isspace(static_cast<unsigned char>(ch)))
        {
            if(tokenStarted) { arguments.push_back(token); token.clear(); tokenStarted = false; }
            continue;
        }
        token += ch;
        tokenStarted = true;
    }

    if(escaped) { error = "trailing escape character"; return false; }
    if(quote != 0) { error = "unterminated quoted argument"; return false; }
    if(tokenStarted) arguments.push_back(token);
    return true;
}

} // namespace shell
} // namespace paras
