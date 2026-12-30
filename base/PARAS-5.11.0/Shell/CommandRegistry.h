/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_SHELL_COMMAND_REGISTRY_H
#define PARAS_SHELL_COMMAND_REGISTRY_H

#include <functional>
#include <map>
#include <string>
#include <vector>

namespace paras {
namespace shell {

struct CommandContext
{
    std::function<void(const std::string&)> write;
};

typedef std::function<int(const std::vector<std::string>&,
                          const CommandContext&)> CommandHandler;

struct CommandInfo
{
    std::string name;
    std::string usage;
    std::string description;
    CommandHandler handler;
};

/** Registry shared by all local shell front ends. Command names are
 * case-insensitive; handlers receive argv including argv[0]. */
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
