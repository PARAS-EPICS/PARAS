// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file LinuxConsole.cpp
 * @brief Linux console of the IOC shell: lines from stdin; output under the log
 *        mutex so shell output and log lines do not interleave.
 */
#include "LinuxConsole.h"

#include <iostream>
#include "../../PVA/PVALog.h"

namespace paras {
namespace shell {

bool LinuxConsole::readLine(std::string& line)
{
    return static_cast<bool>(std::getline(std::cin, line));
}

/** @brief Write `text` to stdout under the log mutex. */
void LinuxConsole::write(const std::string& text)
{
    pva::osal::LogGuard lock(g_logMutex);
    std::cout << text << std::flush;
}

} // namespace shell
} // namespace paras
