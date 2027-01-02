// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file CommandRegistry.cpp
 * @brief The IOC shell's command table.
 *
 * Implements CommandRegistry.h.
 */
#include "CommandRegistry.h"
#include <cctype>

namespace paras {
namespace shell {

/** @brief A command name in lower case (commands match without case). */
std::string normalizeCommandName(const std::string& name)
{
    std::string result(name);
    for(std::string::iterator it = result.begin(); it != result.end(); ++it)
        *it = static_cast<char>(std::tolower(static_cast<unsigned char>(*it)));
    return result;
}

/**
 * @brief Add a command; a name and a handler are required, and a name (case
 *        does not matter) can be registered once.
 */
bool CommandRegistry::add(const CommandInfo& command, std::string* error)
{
    const std::string key = normalizeCommandName(command.name);
    if(key.empty() || !command.handler)
    {
        if(error) *error = "command name and handler are required";
        return false;
    }
    if(commands_.find(key) != commands_.end())
    {
        if(error) *error = "command already registered: " + command.name;
        return false;
    }
    CommandInfo stored = command;
    stored.name = key;
    commands_[key] = stored;
    return true;
}

/** @brief The command `name`, or null. */
const CommandInfo* CommandRegistry::find(const std::string& name) const
{
    std::map<std::string, CommandInfo>::const_iterator it =
        commands_.find(normalizeCommandName(name));
    return it == commands_.end() ? 0 : &it->second;
}

/** @brief Every command, sorted by name. */
std::vector<CommandInfo> CommandRegistry::list() const
{
    std::vector<CommandInfo> result;
    for(std::map<std::string, CommandInfo>::const_iterator it = commands_.begin();
        it != commands_.end(); ++it)
        result.push_back(it->second);
    return result;
}

} // namespace shell
} // namespace paras
