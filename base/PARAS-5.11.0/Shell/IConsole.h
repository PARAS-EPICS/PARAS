/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_SHELL_ICONSOLE_H
#define PARAS_SHELL_ICONSOLE_H

#include <string>

namespace paras {
namespace shell {

/** Platform-provided line console. Implementations may wrap stdin/stdout,
 * UART, USB CDC, or a test harness. IOCShell itself has no OS dependencies. */
class IConsole
{
public:
    virtual ~IConsole() {}
    /** Returns false on end-of-input or permanent console failure. */
    virtual bool readLine(std::string& line) = 0;
    virtual void write(const std::string& text) = 0;
};

} // namespace shell
} // namespace paras

#endif
