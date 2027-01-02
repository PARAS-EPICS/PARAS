// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file IOCShell.cpp
 * @brief The interactive IOC shell (paras>): read a line, split it into words,
 *        run the command registered under the first word.
 *
 * Ctrl-D (end of input) runs the shutdown handler, as "exit" does.
 */
#include "IOCShell.h"
#include "CommandParser.h"
#include <sstream>

namespace paras {
namespace shell {

/**
 * @brief A shell reading `console`, running commands from `registry`, with
 *        `prompt`.
 */
IOCShell::IOCShell(IConsole& console, CommandRegistry& registry,
                   const std::string& prompt)
    : console_(console), registry_(registry), prompt_(prompt),
      version_("unknown"), running_(false), shutdownHandler_()
{}

/** @brief The built-in commands: help [command], version, exit. */
void IOCShell::registerBuiltins(const std::string& version)
{
    version_ = version;
    CommandInfo help;
    help.name = "help";
    help.usage = "help [command]";
    help.description = "List commands or show command usage";
    help.handler = [this](const std::vector<std::string>& args,
                          const CommandContext& context) -> int
    {
        if(args.size() > 2)
        {
            context.write("Usage: help [command]\n");
            return 1;
        }
        if(args.size() == 2)
        {
            const CommandInfo* command = registry_.find(args[1]);
            if(!command) { context.write("Unknown command: " + args[1] + "\n"); return 1; }
            context.write(command->usage + "\n  " + command->description + "\n");
            return 0;
        }
        const std::vector<CommandInfo> commands = registry_.list();
        for(std::vector<CommandInfo>::const_iterator it = commands.begin(); it != commands.end(); ++it)
            context.write(it->name + " - " + it->description + "\n");
        return 0;
    };
    std::string ignored;
    registry_.add(help, &ignored);

    CommandInfo versionCommand;
    versionCommand.name = "version";
    versionCommand.usage = "version";
    versionCommand.description = "Display PARAS version information";
    versionCommand.handler = [this](const std::vector<std::string>& args,
                                    const CommandContext& context) -> int
    {
        if(args.size() != 1) { context.write("Usage: version\n"); return 1; }
        context.write("PARAS " + version_ + "\n");
        return 0;
    };
    registry_.add(versionCommand, &ignored);

    CommandInfo exitCommand;
    exitCommand.name = "exit";
    exitCommand.usage = "exit";
    exitCommand.description = "Request orderly IOC shutdown";
    exitCommand.handler = [this](const std::vector<std::string>& args,
                                 const CommandContext& context) -> int
    {
        if(args.size() != 1) { context.write("Usage: exit\n"); return 1; }
        requestExit();
        if(shutdownHandler_) shutdownHandler_();
        context.write("IOC shutdown requested\n");
        return 0;
    };
    registry_.add(exitCommand, &ignored);
}

/** @brief Read and run lines until exit, end of input or shutdown. */
void IOCShell::run()
{
    running_ = true;
    bool inputEnded = false;
    while(running_)
    {
        console_.write(prompt_);
        std::string line;
        if(!console_.readLine(line)) { inputEnded = true; break; }
        executeLine(line);
    }
    running_ = false;
    if(inputEnded && shutdownHandler_) shutdownHandler_();
}

/**
 * @brief Parse and run one line.
 *
 * @return false when the shell should stop
 */
bool IOCShell::executeLine(const std::string& line)
{
    std::vector<std::string> args;
    std::string error;
    if(!parseCommandLine(line, args, error))
    {
        console_.write("Parse error: " + error + "\n");
        return false;
    }
    if(args.empty()) return true;
    return execute(args) == 0;
}

/**
 * @brief Run a parsed command.
 *
 * @return its result, or -1 for an unknown command
 */
int IOCShell::execute(const std::vector<std::string>& args)
{
    const CommandInfo* command = registry_.find(args[0]);
    if(!command)
    {
        console_.write("Unknown command: " + args[0] + " (try 'help')\n");
        return 1;
    }
    CommandContext context;
    context.write = [this](const std::string& text) { console_.write(text); };
    return command->handler(args, context);
}

/** @brief The function exit (or end of input) calls to shut the IOC down. */
void IOCShell::setShutdownHandler(const std::function<void()>& handler) { shutdownHandler_ = handler; }
/** @brief Stop the shell after the current line. */
void IOCShell::requestExit() { running_ = false; }
/** @brief True while the shell runs. */
bool IOCShell::isRunning() const { return running_; }

} // namespace shell
} // namespace paras
