/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file CommandParser.h
 * @brief Splits an interactive shell line into words: spaces separate, 'single'
 *        or "double" quotes keep a word together, and a backslash takes the
 *        next character literally.
 */
#ifndef PARAS_SHELL_COMMAND_PARSER_H
#define PARAS_SHELL_COMMAND_PARSER_H

#include <string>
#include <vector>

namespace paras {
namespace shell {

/**
 * @brief Small shell tokenizer: whitespace separates arguments; single/double
 *        quotes preserve spaces; backslash escapes the next character.
 */
bool parseCommandLine(const std::string& line,
                      std::vector<std::string>& arguments,
                      std::string& error);

} // namespace shell
} // namespace paras

#endif
