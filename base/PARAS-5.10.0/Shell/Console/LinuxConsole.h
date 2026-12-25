/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_LINUX_CONSOLE_H
#define PARAS_LINUX_CONSOLE_H

#include "../IConsole.h"

namespace paras {
namespace shell {

/** stdin/stdout console backend for interactive Linux IOC use. */
class LinuxConsole : public IConsole
{
public:
    virtual bool readLine(std::string& line);
    virtual void write(const std::string& text);
};

} // namespace shell
} // namespace paras

#endif
