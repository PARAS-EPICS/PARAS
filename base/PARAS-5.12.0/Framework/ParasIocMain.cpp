// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ParasIocMain.cpp
 * @brief PARAS-FRAMEWORK: paras::iocMain(), a standard IOC program (EPICS
 *        softIoc).
 *
 *   prog [-b board.hal] [-d file.dbd]... [-m "P=..,R=.."] [--no-shell] [-h] db-file...
 *   prog [--no-shell] st.cmd           (EPICS-style start-up script, ParasStartup.h)
 */
#include "ParasIoc.h"
#include "ParasStartup.h"
#include "PVALog.h"
#if PARAS_SHELL
#include "Shell/CommandRegistry.h"
#endif

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace paras {

namespace {

/** @brief Print the command line of paras-ioc. */
void usage(const char* prog)
{
    std::printf("PARAS-FRAMEWORK %s IOC\n"
                "usage: %s [-b board.hal] [-d file.dbd]... [-m \"P=..,R=..\"] [--no-shell] db-file...\n"
                "       %s [--no-shell] st.cmd   (start-up script: epicsEnvSet, dbLoadDatabase,\n"
                "                               dbLoadRecords, iocInit, then shell commands)\n"
                "  -b board.hal  board file: hardware devices and their drivers (docs/HAL.md)\n"
                "  -d file.dbd   extra device-support DBD (support modules); repeatable\n"
                "  -m macros     macros for the db files that follow (\"\" clears)\n"
                "  --no-shell    no interactive shell (daemon); stop with SIGINT/SIGTERM\n"
                "Ports: EPICS_PVA_SERVER_PORT, EPICS_PVA_BROADCAST_PORT, EPICS_CA_SERVER_PORT, ...\n",
                PARAS_VERSION_TEXT, prog, prog);
}

/** @brief A database file from the command line and its macros (-m). */
struct DbArg
{
    std::string file;
    std::string macros;
};

} // namespace

/**
 * @brief The main of an IOC program: either an st.cmd script (EPICS style: it
 *        loads and starts the IOC), or options -d database, -m macros, -b
 *        board, --no-shell.
 *
 * The Ioc lives for the whole process (a shell task may outlive run()).
 */
int iocMain(int argc, char** argv, const std::function<bool(Ioc&)>& setup)
{
    const char* prog = argc > 0 ? argv[0] : "paras-ioc";
    std::vector<std::string> dbds;
    std::string boardFile;
    std::vector<DbArg> dbs;
    std::string macros;
    IocConfig config = IocConfig::fromEnvironment();

    for(int i = 1; i < argc; ++i)
    {
        const std::string a = argv[i];
        if(a == "-h" || a == "--help")
        {
            usage(prog);
            return EXIT_SUCCESS;
        }
        if(a == "--no-shell")
        {
            config.shell = false;
            continue;
        }
        if((a == "-d" || a == "-m" || a == "-b" || a == "--board") && i + 1 >= argc)
        {
            std::fprintf(stderr, "%s: %s needs an argument\n", prog, a.c_str());
            usage(prog);
            return EXIT_FAILURE;
        }
        if(a == "-b" || a == "--board")
        {
            boardFile = argv[++i];
            continue;
        }
        if(a == "-d")
        {
            dbds.push_back(argv[++i]);
            continue;
        }
        if(a == "-m")
        {
            macros = argv[++i];
            continue;
        }
        if(!a.empty() && a[0] == '-')
        {
            std::fprintf(stderr, "%s: unknown option %s\n", prog, a.c_str());
            usage(prog);
            return EXIT_FAILURE;
        }
        DbArg db;
        db.file = a;
        db.macros = macros;
        dbs.push_back(db);
    }
    if(dbs.empty())
    {
        usage(prog);
        return EXIT_FAILURE;
    }

    /* st.cmd: the script loads and starts the IOC (EPICS style). */
    const std::string& first = dbs[0].file;
    if(first.size() > 4 && first.compare(first.size() - 4, 4, ".cmd") == 0)
    {
        if(dbs.size() > 1 || !dbds.empty() || !boardFile.empty())
        {
            std::fprintf(stderr, "%s: with a start-up script, load everything from the script\n", prog);
            return EXIT_FAILURE;
        }
        StartupHooks hooks;
        bool setupFailed = false;
        const bool shell = config.shell;
        hooks.makeIoc = [&]() -> Ioc*
        {
            IocConfig c = IocConfig::fromEnvironment();      // after the script's epicsEnvSet
            c.shell = shell;
            static Ioc* made = new Ioc(c);                    // lives for the process
            if(setup && !setup(*made))
            {
                setupFailed = true;
                return 0;
            }
            return made;
        };
#if PARAS_SHELL
        hooks.shellCommand = [](Ioc& ioc, const std::vector<std::string>& args) -> int
        {
            const shell::CommandInfo* c = ioc.shellCommands().find(args[0]);
            if(c == 0)
            {
                std::printf("Unknown command: %s\n", args[0].c_str());
                return 1;
            }
            shell::CommandContext context;
            context.write = [](const std::string& text) { std::fputs(text.c_str(), stdout); };
            const int status = c->handler(args, context);
            std::fflush(stdout);
            return status;
        };
#endif
        Ioc* ioc = 0;
        if(!runStartupScript(first, hooks, ioc))
        {
            if(setupFailed)
                std::fprintf(stderr, "%s: application setup failed\n", prog);
            if(ioc != 0)
                ioc->stop();
            return EXIT_FAILURE;
        }
        return ioc->run();
    }

    static Ioc* ioc = new Ioc(config);   // lives for the process (shell task may outlive run())
    if(setup && !setup(*ioc))
    {
        std::fprintf(stderr, "%s: application setup failed\n", prog);
        return EXIT_FAILURE;
    }
    if(!boardFile.empty() && !ioc->loadBoard(boardFile))
        return EXIT_FAILURE;
    for(const std::string& dbd : dbds)
        if(!ioc->loadDbd(dbd))
            return EXIT_FAILURE;
    for(const DbArg& db : dbs)
        if(!ioc->loadDatabase(db.file, db.macros))
            return EXIT_FAILURE;
    if(!ioc->start())
        return EXIT_FAILURE;
    return ioc->run();
}

} // namespace paras
