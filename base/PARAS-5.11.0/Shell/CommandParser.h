/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_SHELL_COMMAND_PARSER_H
#define PARAS_SHELL_COMMAND_PARSER_H

#include <string>
#include <vector>

namespace paras {
namespace shell {

/** Small shell tokenizer: whitespace separates arguments; single/double
 * quotes preserve spaces; backslash escapes the next character. */
bool parseCommandLine(const std::string& line,
                      std::vector<std::string>& arguments,
                      std::string& error);

} // namespace shell
} // namespace paras

#endif
