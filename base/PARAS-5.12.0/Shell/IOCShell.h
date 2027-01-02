/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file IOCShell.h
 * @brief IOCShell: the prompt loop. run() reads a line from the console, splits
 *        it (CommandParser.h), looks up the first word in the registry and
 *        calls the handler, until exit.
 *
 * Built-in commands: help, version, exit (which also runs the shutdown
 * handler). executeLine() runs one line without the loop (used by the tests).
 */
#ifndef PARAS_IOC_SHELL_H
#define PARAS_IOC_SHELL_H

#include "CommandRegistry.h"
#include "IConsole.h"
#include <string>
#include <functional>

namespace paras {
namespace shell {

/**
 * @brief Portable command loop.
 *
 * It owns neither the console nor the registry. Run it in a dedicated
 * task/thread if console input may block.
 */
class IOCShell
{
public:
    IOCShell(IConsole& console, CommandRegistry& registry,
             const std::string& prompt = "paras> ");
    void registerBuiltins(const std::string& version);
    void setShutdownHandler(const std::function<void()>& handler);
    void run();
    bool executeLine(const std::string& line);
    void requestExit();
    bool isRunning() const;

private:
    IConsole& console_;
    CommandRegistry& registry_;
    std::string prompt_;
    std::string version_;
    bool running_;
    std::function<void()> shutdownHandler_;

    int execute(const std::vector<std::string>& arguments);
};

} // namespace shell
} // namespace paras

#endif
