// SPDX-License-Identifier: LicenseRef-PARAS
#include "LinuxConsole.h"

#include <iostream>
#include "../../PVA/PVALog.h"

namespace paras {
namespace shell {

bool LinuxConsole::readLine(std::string& line)
{
    return static_cast<bool>(std::getline(std::cin, line));
}

void LinuxConsole::write(const std::string& text)
{
    pva::osal::LogGuard lock(g_logMutex);
    std::cout << text << std::flush;
}

} // namespace shell
} // namespace paras
