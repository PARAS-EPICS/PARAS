/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file CommandRegistry.h
 * @brief The IOC shell's command table.
 *
 * A command is a name, a usage line, a one-line description (shown by help) and
 * a handler called with the parsed words (argv[0] is the command) and a context
 * whose write() prints to the console that ran it. The handler's return value
 * is the command's status (0 for success). Modules add their own commands at
 * start-up; for example:
 *
 *   registry.add({"psuShow", "psuShow [port]", "Show PSU ports",
 *                 [](const std::vector\<std::string>& argv,
 *                    const CommandContext& ctx) { ctx.write("...\\n"); return 0; }});
 */
#ifndef PARAS_SHELL_COMMAND_REGISTRY_H
#define PARAS_SHELL_COMMAND_REGISTRY_H

#include <functional>
#include <map>
#include <string>
#include <vector>

namespace paras {
namespace shell {

/**
 * @brief What a command gets besides its arguments: where to write its output.
 */
struct CommandContext
{
    std::function<void(const std::string&)> write;
};

typedef std::function<int(const std::vector<std::string>&,
                          const CommandContext&)> CommandHandler;

/** @brief A shell command: name, usage, description and handler. */
struct CommandInfo
{
    std::string name;
    std::string usage;
    std::string description;
    CommandHandler handler;
};

/**
 * @brief Registry shared by all local shell front ends.
 *
 * Command names are case-insensitive; handlers receive argv including argv[0].
 */
class CommandRegistry
{
public:
    bool add(const CommandInfo& command, std::string* error = 0);
    const CommandInfo* find(const std::string& name) const;
    std::vector<CommandInfo> list() const;

private:
    std::map<std::string, CommandInfo> commands_;
};

std::string normalizeCommandName(const std::string& name);

} // namespace shell
} // namespace paras

#endif
