// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file IOCShellTest.cpp
 * @brief IOC shell: registering a command, help and version output, running a
 *        command, an unknown command's message, and quoting in the command
 *        parser (an unclosed quote is an error).
 */
#include "Shell/IOCShell.h"
#include "Shell/CommandParser.h"
#include <cassert>
#include <iostream>
#include <sstream>

/** @brief A console that reads scripted input and keeps the output. */
class TestConsole : public paras::shell::IConsole
{
public:
    /** @brief Lines to read from `input`. */
    explicit TestConsole(const std::string& input) : input_(input), pos_(0) {}
    bool readLine(std::string& line) override
    {
        if(pos_ >= input_.size()) return false;
        const std::string::size_type end = input_.find('\n', pos_);
        if(end == std::string::npos) { line = input_.substr(pos_); pos_ = input_.size(); }
        else { line = input_.substr(pos_, end - pos_); pos_ = end + 1; }
        return true;
    }
    /** @brief Keep `text`. */
    void write(const std::string& text) override { output_ << text; }
    /** @brief Everything written. */
    std::string output() const { return output_.str(); }
private:
    std::string input_;
    std::string::size_type pos_;
    std::ostringstream output_;
};

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    using namespace paras::shell;
    TestConsole console("help\nversion\necho 'hello world'\nnot-a-command\nexit\n");
    CommandRegistry registry;
    IOCShell shell(console, registry);
    shell.registerBuiltins("15.0-test");

    CommandInfo echo;
    echo.name = "echo";
    echo.usage = "echo <text>";
    echo.description = "Test argument handling";
    echo.handler = [](const std::vector<std::string>& args,
                      const CommandContext& context) -> int
    {
        if(args.size() != 2) return 2;
        context.write(args[1] + "\n");
        return 0;
    };
    assert(registry.add(echo));
    shell.run();

    const std::string output = console.output();
    assert(output.find("help - List commands") != std::string::npos);
    assert(output.find("PARAS 15.0-test") != std::string::npos);
    assert(output.find("hello world") != std::string::npos);
    assert(output.find("Unknown command: not-a-command") != std::string::npos);

    std::vector<std::string> args;
    std::string error;
    assert(parseCommandLine("pvinfo 'TEST:AI'", args, error));
    assert(args.size() == 2 && args[1] == "TEST:AI");
    assert(!parseCommandLine("pvinfo 'TEST:AI", args, error));
    assert(error == "unterminated quoted argument");

    std::cout << "IOCShellTest: PASS\n";
    return 0;
}
