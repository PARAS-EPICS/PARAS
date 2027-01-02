/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file IOCCommands.h
 * @brief The IOC's shell commands (dbl, dbpr, dbgf, dbgrep, dbtr, dbior,
 *        pvlist, pvinfo, timeShow, postEvent ...): reports on records, fields
 *        and drivers, named as in EPICS iocsh.
 */
#ifndef PARAS_IOC_SHELL_COMMANDS_H
#define PARAS_IOC_SHELL_COMMANDS_H

#include "CommandRegistry.h"

class PARASIOC;

namespace paras {
namespace shell {

/** @brief Register local IOC commands backed by the shared PARAS IOC APIs. */
void registerIOCCommands(CommandRegistry& registry, PARASIOC& ioc);

} // namespace shell
} // namespace paras

#endif
