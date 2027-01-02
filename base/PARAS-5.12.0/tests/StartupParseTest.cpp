// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file StartupParseTest.cpp
 * @brief StartupParseTest: the st.cmd syntax (Framework/ParasStartup.h) - iocsh
 *        call and shell forms, quoting, commas, comments, includes, environment
 *        expansion with defaults, and the errors; and an application's start-up
 *        commands (Ioc::addStartupCommand) run before iocInit.
 */
#include "ParasStartup.h"
#include "ParasIoc.h"

#include <cstdio>
#include <fstream>
#include <cstdlib>
#include <string>
#include <vector>

static int failures = 0;
static int checks = 0;

/** @brief Count a check; print it when it fails. */
static void check(bool ok, const char* what)
{
    ++checks;
    if(!ok)
    {
        ++failures;
        std::printf("FAIL: %s\n", what);
    }
}

/** @brief True when `line` parses into `want`. */
static bool parsed(const std::string& line, const std::vector<std::string>& want)
{
    std::vector<std::string> got;
    std::string error;
    return paras::parseStartupLine(line, got, error) && got == want;
}

/** @brief True when `line` is refused with an error containing `errorPart`. */
static bool refused(const std::string& line, const std::string& errorPart)
{
    std::vector<std::string> got;
    std::string error;
    return !paras::parseStartupLine(line, got, error) && error.find(errorPart) != std::string::npos;
}

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    typedef std::vector<std::string> V;
    check(parsed("dbLoadRecords(\"a.db\", \"P=X:,R=1\")", V{"dbLoadRecords", "a.db", "P=X:,R=1"}),
          "call form, quoted arguments with commas inside");
    check(parsed("  iocInit()  ", V{"iocInit"}), "call form, no arguments");
    check(parsed("iocInit();", V{"iocInit"}), "call form, trailing ;");
    check(parsed("x_registerRecordDeviceDriver(pdbbase)", V{"x_registerRecordDeviceDriver", "pdbbase"}),
          "call form, bare word");
    check(parsed("epicsEnvSet(\"A\", \"\")", V{"epicsEnvSet", "A", ""}), "empty quoted argument kept");
    check(parsed("f(\"say \\\"hi\\\"\")", V{"f", "say \"hi\""}), "escaped quotes");
    check(parsed("f('a,b', c)", V{"f", "a,b", "c"}), "single quotes");
    check(parsed("f (1) # note", V{"f", "1"}), "space before ( and a trailing comment");
    check(parsed("dbLoadRecords \"a b.db\" P=X:", V{"dbLoadRecords", "a b.db", "P=X:"}), "shell form");
    check(parsed("dbl", V{"dbl"}), "shell form, one word");
    check(parsed("# comment", V{}), "comment line");
    check(parsed("   ", V{}), "blank line");
    check(parsed("< common.cmd", V{"<", "common.cmd"}), "include");
    check(parsed("<\"my file.cmd\"", V{"<", "my file.cmd"}), "include, quoted");
    check(refused("f(1", "missing ')'"), "missing )");
    check(refused("f(1) g", "text after ')'"), "text after )");
    check(refused("f(\"1)", "missing ')'") || refused("f(\"1)", "unterminated"), "unterminated quote");
    check(refused("echo \"abc", "unterminated"), "shell form unterminated quote");

    ::setenv("PARAS_ST_A", "alpha", 1);
    ::unsetenv("PARAS_ST_UNSET");
    std::vector<std::string> missing;
    check(paras::expandEnvironment("$(PARAS_ST_A)/${PARAS_ST_A}", &missing) == "alpha/alpha" && missing.empty(),
          "$() and ${} expanded");
    check(paras::expandEnvironment("$(PARAS_ST_UNSET=dflt)") == "dflt", "default of an unset variable");
    check(paras::expandEnvironment("$(PARAS_ST_A=dflt)") == "alpha", "a set variable wins over the default");
    missing.clear();
    check(paras::expandEnvironment("x$(PARAS_ST_UNSET)y", &missing) == "xy" && missing.size() == 1 &&
          missing[0] == "PARAS_ST_UNSET", "unset without default: empty and reported");
    check(paras::expandEnvironment("$(unclosed") == "$(unclosed", "unclosed $( left as it is");
    check(paras::expandEnvironment("cost $5") == "cost $5", "a lone $ left as it is");

    /* Application start-up commands, before iocInit (Ioc::addStartupCommand). */
    {
        std::vector<std::vector<std::string> > calls;
        paras::Ioc* made = 0;
        paras::StartupHooks hooks;
        hooks.makeIoc = [&]() -> paras::Ioc*
        {
            static paras::Ioc ioc;            // never started: no ports opened
            made = &ioc;
            static bool added = false;
            if(!added)
            {
                added = true;
                check(ioc.addStartupCommand("appLoad", "appLoad FILE [MACROS]",
                                            [&calls](const std::vector<std::string>& a)
                                            { calls.push_back(a); return a.size() > 1 && a[1] == "bad" ? 1 : 0; }),
                      "addStartupCommand accepts a new name");
                check(!ioc.addStartupCommand("appLoad", "", [](const std::vector<std::string>&) { return 0; }),
                      "addStartupCommand refuses a taken name");
                check(!ioc.addStartupCommand("dbLoadRecords", "", [](const std::vector<std::string>&) { return 0; }),
                      "addStartupCommand refuses the script's own commands");
                check(ioc.startupCommands().size() == 1 && ioc.startupCommands()[0].second == "appLoad FILE [MACROS]",
                      "startupCommands lists name and usage");
            }
            return &ioc;
        };
        const std::string path = "/tmp/paras-startup-test.cmd";
        {
            std::ofstream f(path.c_str());
            f << "#!../../bin/LINUX/app\n"
                 "appLoad(\"a.json\", \"P=X:\")\n"
                 "unknownThing(1)\n"
                 "appLoad bad\n"
                 "appLoad(\"never.json\")\n";
        }
        paras::Ioc* ioc = 0;
        const bool ok = paras::runStartupScript(path, hooks, ioc);
        check(!ok && ioc == made && made != 0, "script with a failing start-up command does not start the IOC");
        check(calls.size() == 2 && calls[0] == std::vector<std::string>({"appLoad", "a.json", "P=X:"}) &&
              calls[1] == std::vector<std::string>({"appLoad", "bad"}),
              "start-up command runs with its arguments before iocInit; a failure stops the script");
        int result = -1;
        check(!made->runStartupCommand(std::vector<std::string>({"unknownThing"}), result),
              "runStartupCommand: false for a name that is not registered");
        std::remove(path.c_str());
    }

    if(failures)
    {
        std::printf("StartupParseTest: FAIL (%d of %d checks)\n", failures, checks);
        return 1;
    }
    std::printf("StartupParseTest: PASS (%d checks: iocsh call and shell forms, quoting, comments, "
                "includes, environment expansion, errors, application start-up commands)\n", checks);
    return 0;
}
