/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file LinuxConsole.h
 * @brief Linux console of the IOC shell: lines from stdin; output under the log
 *        mutex so shell output and log lines do not interleave.
 */
#ifndef PARAS_LINUX_CONSOLE_H
#define PARAS_LINUX_CONSOLE_H

#include "../IConsole.h"

namespace paras {
namespace shell {

/** @brief stdin/stdout console backend for interactive Linux IOC use. */
class LinuxConsole : public IConsole
{
public:
    virtual bool readLine(std::string& line);
    virtual void write(const std::string& text);
};

} // namespace shell
} // namespace paras

#endif
