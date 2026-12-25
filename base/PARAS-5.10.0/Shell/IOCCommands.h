/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_IOC_SHELL_COMMANDS_H
#define PARAS_IOC_SHELL_COMMANDS_H

#include "CommandRegistry.h"

class PARASIOC;

namespace paras {
namespace shell {

/** Register local IOC commands backed by the shared PARAS IOC APIs. */
void registerIOCCommands(CommandRegistry& registry, PARASIOC& ioc);

} // namespace shell
} // namespace paras

#endif
