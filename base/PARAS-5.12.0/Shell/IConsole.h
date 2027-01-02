/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file IConsole.h
 * @brief IConsole: the line console the IOC shell reads from and writes to,
 *        provided by each platform.
 */
#ifndef PARAS_SHELL_ICONSOLE_H
#define PARAS_SHELL_ICONSOLE_H

#include <string>

namespace paras {
namespace shell {

/**
 * @brief Platform-provided line console.
 *
 * Implementations may wrap stdin/stdout, UART, USB CDC, or a test harness.
 * IOCShell itself has no OS dependencies.
 */
class IConsole
{
public:
    /** @brief Deleted through this interface. */
    virtual ~IConsole() {}
    /** @brief Returns false on end-of-input or permanent console failure. */
    virtual bool readLine(std::string& line) = 0;
    virtual void write(const std::string& text) = 0;
};

} // namespace shell
} // namespace paras

#endif
