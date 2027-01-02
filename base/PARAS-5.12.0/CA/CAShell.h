/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_CA_SHELL_H
#define PARAS_CA_SHELL_H

/**
 * @file CAShell.h
 * @brief IOC shell commands for the CA server (built with PARAS_SHELL=y):
 *
 *   casr [level]     CA server report: port, circuits, and per client
 *                    user@host, protocol version, channel and subscription
 *                    counts; level 1 lists each client's channels
 *   catrace [0|1]    log searches, connections and channel creations with
 *                    millisecond time stamps (no argument: show the setting)
 */

namespace paras {
namespace shell { class CommandRegistry; }
namespace ca {

class CAServer;
void registerCACommands(shell::CommandRegistry& registry, CAServer& server);

} // namespace ca
} // namespace paras

#endif
