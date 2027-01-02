// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ParasStartup.cpp
 * @brief PARAS-FRAMEWORK: EPICS-style start-up scripts (see ParasStartup.h).
 */
#include "AccessSecurity.h"
#include "ParasStartup.h"
#include "OSALConfig.h"
#ifndef OSAL_TARGET_OS
#error "OSALConfig.h must define OSAL_TARGET_OS before the OS tests below"
#endif
#include "ParasIoc.h"
#include "PVALog.h"
#include "Shell/CommandParser.h"

#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

/* Scripts need a file system and the environment: Linux and RTEMS, and
 * FreeRTOS on ZynqMP with the read-only file system linked into the image
 * (PARAS_STARTUP_ROMFS; no chdir there, so `cd` is refused). Elsewhere
 * (FreeRTOS POSIX simulator, uC/OS-III, Zephyr) the parser is there for tests
 * and runStartupScript() reports that scripts are not available. */
#if OSAL_TARGET_OS == OSAL_OS_LINUX || OSAL_TARGET_OS == OSAL_OS_RTEMS
#define PARAS_STARTUP_SCRIPTS 1
#define PARAS_STARTUP_CHDIR 1
#include <fstream>
#include <unistd.h>
extern char** environ;
#elif defined(PARAS_STARTUP_ROMFS)
#define PARAS_STARTUP_SCRIPTS 1
#define PARAS_STARTUP_CHDIR 0
#include <fstream>
/* newlib declares these only for POSIX builds, not with -std=c++11 (strict
 * ANSI); they are in its libc either way. */
extern "C" int setenv(const char* name, const char* value, int overwrite);
extern char** environ;
#else
#define PARAS_STARTUP_SCRIPTS 0
#endif

namespace paras {

/**
 * @brief Expand $(NAME) and ${NAME} (with an optional default: $(NAME=default))
 *        from the environment; names not set are listed in missing.
 */
std::string expandEnvironment(const std::string& text, std::vector<std::string>* missing)
{
    std::string out;
    for(std::size_t i = 0; i < text.size(); ++i)
    {
        if(text[i] == '$' && i + 1 < text.size() && (text[i + 1] == '(' || text[i + 1] == '{'))
        {
            const char close = text[i + 1] == '(' ? ')' : '}';
            const std::size_t end = text.find(close, i + 2);
            if(end != std::string::npos)
            {
                std::string name = text.substr(i + 2, end - i - 2);
                std::string fallback;
                bool hasFallback = false;
                const std::size_t eq = name.find('=');
                if(eq != std::string::npos)
                {
                    fallback = name.substr(eq + 1);
                    name.erase(eq);
                    hasFallback = true;
                }
                const char* v = std::getenv(name.c_str());
                if(v != 0)
                    out += v;
                else if(hasFallback)
                    out += fallback;
                else if(missing != 0)
                    missing->push_back(name);
                i = end;
                continue;
            }
        }
        out += text[i];
    }
    return out;
}

namespace {

/** @brief `s` without leading and trailing blanks. */
std::string trim(const std::string& s)
{
    std::size_t b = 0, e = s.size();
    while(b < e && std::isspace(static_cast<unsigned char>(s[b])))
        ++b;
    while(e > b && std::isspace(static_cast<unsigned char>(s[e - 1])))
        --e;
    return s.substr(b, e - b);
}

/** @brief One argument of a call: trimmed, quotes removed, \" kept as ". */
std::string unquote(const std::string& raw)
{
    const std::string s = trim(raw);
    if(s.size() >= 2 && (s[0] == '"' || s[0] == '\'') && s[s.size() - 1] == s[0])
    {
        std::string out;
        for(std::size_t i = 1; i + 1 < s.size(); ++i)
        {
            if(s[i] == '\\' && i + 2 < s.size())
                ++i;
            out += s[i];
        }
        return out;
    }
    return s;
}

} // namespace

/**
 * @brief One st.cmd line: environment variables expanded, comments dropped,
 *        then split into the command and its arguments.
 */
bool parseStartupLine(const std::string& line, std::vector<std::string>& args, std::string& error)
{
    args.clear();
    error.clear();
    std::string s = trim(line);
    if(s.empty() || s[0] == '#')
        return true;
    if(s[0] == '<')                                  // < file
    {
        args.push_back("<");
        args.push_back(unquote(s.substr(1)));
        return true;
    }
    /* name(arg, "arg") */
    std::size_t n = 0;
    while(n < s.size() && (std::isalnum(static_cast<unsigned char>(s[n])) || s[n] == '_'))
        ++n;
    std::size_t p = n;
    while(p < s.size() && std::isspace(static_cast<unsigned char>(s[p])))
        ++p;
    if(n > 0 && p < s.size() && s[p] == '(')
    {
        std::size_t close = s.size();
        while(close > p && s[close - 1] != ')')
            --close;
        if(close == p)
        {
            error = "missing ')'";
            return false;
        }
        const std::string rest = trim(s.substr(close));
        if(!rest.empty() && rest != ";" && rest[0] != '#')
        {
            error = "text after ')': " + rest;
            return false;
        }
        args.push_back(s.substr(0, n));
        const std::string inner = s.substr(p + 1, close - 1 - (p + 1));
        std::string item;
        char quote = 0;
        bool any = false;
        for(std::size_t i = 0; i < inner.size(); ++i)
        {
            const char c = inner[i];
            if(quote != 0)
            {
                if(c == '\\' && i + 1 < inner.size())
                {
                    item += c;
                    item += inner[++i];
                    continue;
                }
                if(c == quote)
                    quote = 0;
                item += c;
                continue;
            }
            if(c == '"' || c == '\'')
                quote = c;
            if(c == ',')
            {
                args.push_back(unquote(item));
                item.clear();
                any = true;
                continue;
            }
            item += c;
        }
        if(quote != 0)
        {
            error = "unterminated quoted argument";
            return false;
        }
        if(any || !trim(item).empty())
            args.push_back(unquote(item));
        return true;
    }
    /* name arg "arg" (the IOC shell's own syntax) */
    return shell::parseCommandLine(s, args, error);
}

#if PARAS_STARTUP_SCRIPTS
namespace {

/**
 * @brief True for a \<name>_registerRecordDeviceDriver call (EPICS st.cmd;
 *        accepted and ignored: PARAS registers at start).
 */
bool isRegisterCall(const std::string& name)
{
    const std::string suffix = "_registerRecordDeviceDriver";
    return name.size() > suffix.size() && name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0;
}

/**
 * @brief Runs st.cmd scripts line by line, creating the IOC when a command
 *        first needs it.
 */
struct Runner
{
    const StartupHooks& hooks;
    Ioc*& ioc;
    bool started;
    int depth;

    /** @brief A runner with `h`; `i` receives the IOC it makes. */
    Runner(const StartupHooks& h, Ioc*& i) : hooks(h), ioc(i), started(false), depth(0) {}

    /** @brief The IOC, made on first use. */
    Ioc* need()
    {
        if(ioc == 0)
            ioc = hooks.makeIoc();
        return ioc;
    }

    /** @brief Print `where: what` and return false. */
    bool fail(const std::string& where, const std::string& what)
    {
        std::fprintf(stderr, "%s: %s\n", where.c_str(), what.c_str());
        return false;
    }

    /**
     * @brief Run every command of the script `path` (with < includes, at most
     *        16 deep).
     *
     * @return false at the first failing command
     */
    bool file(const std::string& path)
    {
        std::ifstream in(path.c_str());
        if(!in)
            return fail(path, std::string("cannot open: ") + std::strerror(errno));
        if(++depth > 16)
            return fail(path, "< nested too deeply");
        std::string line;
        int number = 0;
        bool ok = true;
        while(ok && std::getline(in, line))
        {
            ++number;
            if(number == 1 && line.compare(0, 2, "#!") == 0)
                continue;
            ok = command(path + ":" + std::to_string(number), line);
        }
        --depth;
        return ok;
    }

    /**
     * @brief Run one command line: expand $(VAR) (warning about unset ones),
     *        parse it and dispatch.
     */
    bool command(const std::string& where, const std::string& line)
    {
        std::vector<std::string> missing;
        const std::string expanded = expandEnvironment(line, &missing);
        for(std::size_t i = 0; i < missing.size(); ++i)
            std::fprintf(stderr, "%s: warning: $(%s) is not set\n", where.c_str(), missing[i].c_str());
        std::vector<std::string> a;
        std::string error;
        if(!parseStartupLine(expanded, a, error))
            return fail(where, error);
        if(a.empty())
            return true;
        const std::string& cmd = a[0];
        if(cmd == "<")
            return file(a.size() > 1 ? a[1] : std::string());
        if(cmd == "epicsEnvSet")
        {
            if(a.size() < 2 || a[1].empty())
                return fail(where, "epicsEnvSet NAME VALUE");
            if(ioc != 0 && a[1].compare(0, 6, "EPICS_") == 0 && !started)
                std::fprintf(stderr, "%s: note: %s set after the first dbLoad: server ports already chosen\n",
                             where.c_str(), a[1].c_str());
            ::setenv(a[1].c_str(), a.size() > 2 ? a[2].c_str() : "", 1);
            return true;
        }
        if(cmd == "epicsEnvShow")
        {
            if(a.size() > 1)
            {
                const char* v = std::getenv(a[1].c_str());
                std::printf("%s=%s\n", a[1].c_str(), v ? v : "");
            }
            else
                for(char** e = environ; e && *e; ++e)
                    std::printf("%s\n", *e);
            return true;
        }
        if(cmd == "cd")
        {
#if PARAS_STARTUP_CHDIR
            if(a.size() < 2 || ::chdir(a[1].c_str()) != 0)
                return fail(where, "cd " + (a.size() > 1 ? a[1] : std::string()) + ": " + std::strerror(errno));
            return true;
#else
            return fail(where, "cd: not available on this target (use absolute paths, e.g. $(TOP)/db/x.db)");
#endif
        }
        if(started)
        {
            /* After iocInit: IOC shell commands (dbl, dbpr, ...). */
            if(!hooks.shellCommand)
                return fail(where, "no IOC shell in this build: " + cmd);
            hooks.shellCommand(*ioc, a);
            return true;                       // as iocsh: a failing command does not stop the script
        }
        if(isRegisterCall(cmd))
            return true;                       // EPICS habit; PARAS registers at build time
        if(cmd == "dbLoadDatabase")
        {
            if(a.size() < 2)
                return fail(where, "dbLoadDatabase FILE");
            return need() && ioc->loadDbd(a[1]) ? true : fail(where, "dbLoadDatabase " + a[1] + " failed");
        }
        if(cmd == "halLoadBoard")
        {
            /* The board file (docs/HAL.md): hardware devices and their
             * drivers, for records with DTYP "Driver". Before the records
             * that use them, before iocInit; on an image "$(TOP)/board.hal". */
            if(a.size() != 2)
                return fail(where, "halLoadBoard FILE");
            return need() && ioc->loadBoard(a[1]) ? true : fail(where, "halLoadBoard " + a[1] + " failed");
        }
        if(cmd == "dbLoadRecords")
        {
            if(a.size() < 2)
                return fail(where, "dbLoadRecords FILE [MACROS]");
            return need() && ioc->loadDatabase(a[1], a.size() > 2 ? a[2] : std::string())
                   ? true : fail(where, "dbLoadRecords " + a[1] + " failed");
        }
        if(cmd == "asSetFilename")
        {
            /* Access security (docs/ACCESS_SECURITY.md): the .acf that
             * iocInit loads; before iocInit. */
            if(a.size() != 2 || a[1].empty())
                return fail(where, "asSetFilename FILE");
            return need() && ioc->setAccessSecurityFile(a[1]) ? true : fail(where, "asSetFilename failed");
        }
        if(cmd == "asSetSubstitutions")
        {
            if(a.size() != 2)
                return fail(where, "asSetSubstitutions \"NAME=VALUE,...\"");
            paras::as::AccessSecurity::instance().setSubstitutions(a[1]);
            return true;
        }
        if(cmd == "iocInit")
        {
            if(!need() || !ioc->start())
                return fail(where, "iocInit failed");
            started = true;
            return true;
        }
        /* The application's own start-up commands (Ioc::addStartupCommand). */
        if(Ioc* app = need())
        {
            int result = 0;
            if(app->runStartupCommand(a, result))
                return result == 0 ? true : fail(where, cmd + " failed");
        }
        std::fprintf(stderr, "%s: warning: '%s' is not a PARAS start-up command; skipped\n", where.c_str(),
                     cmd.c_str());
        return true;
    }
};

} // namespace

bool runStartupScript(const std::string& path, const StartupHooks& hooks, Ioc*& ioc)
{
    Runner r(hooks, ioc);
    if(!r.file(path))
        return false;
    if(!r.started)
    {
        std::fprintf(stderr, "%s: no iocInit()\n", path.c_str());
        return false;
    }
    return true;
}
#else
bool runStartupScript(const std::string& path, const StartupHooks&, Ioc*&)
{
    std::fprintf(stderr, "%s: start-up scripts need a file system (Linux, RTEMS)\n", path.c_str());
    return false;
}
#endif

} // namespace paras
