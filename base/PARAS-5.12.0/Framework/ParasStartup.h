/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_FRAMEWORK_STARTUP_H
#define PARAS_FRAMEWORK_STARTUP_H
/**
 * @file ParasStartup.h
 * @brief PARAS-FRAMEWORK: EPICS-style start-up scripts (st.cmd).
 *
 *     #!../../bin/LINUX/gateway
 *     epicsEnvSet("TOP", "../..")
 *     epicsEnvSet("EPICS_PVAS_TLS_KEYCHAIN", "/etc/paras/gateway.p12")
 *     cd "$(TOP)/iocBoot/iocGateway"
 *     dbLoadDatabase("$(TOP)/dbd/gateway.dbd")
 *     gateway_registerRecordDeviceDriver(pdbbase)
 *     dbLoadRecords("$(TOP)/db/tifr_gateway.db", "P=LINAC:")
 *     iocInit()
 *     dbl
 *
 * Run as `prog st.cmd` (paras::iocMain): the commands before iocInit()
 * configure and load; iocInit() starts the IOC; the lines after it are IOC
 * shell commands (dbl, dbpr, ...), then the interactive shell runs.
 *
 * Syntax as the EPICS iocsh: `name(arg, "arg")` or `name arg "arg"`; '#'
 * comments; $(NAME), ${NAME} and $(NAME=default) from the environment.
 *
 * Commands before iocInit():
 *   epicsEnvSet NAME VALUE        set an environment variable
 *   epicsEnvShow [NAME]           print the environment (or one variable)
 *   cd DIR                        change directory
 *   < FILE                        run the lines of FILE here
 *   dbLoadDatabase FILE           load a .dbd file (device() lines; the core's
 *                                 own definitions are built in)
 *   dbLoadRecords FILE [MACROS]   load a database ("P=LINAC:,R=CAV1")
 *   \<name>_registerRecordDeviceDriver pdbbase
 *                                 accepted for EPICS compatibility (nothing to do)
 *   iocInit                       start the IOC (records, scanners, servers)
 * and the application's start-up commands (Ioc::addStartupCommand, e.g. a
 * sequencer's seqLoad). Other commands before iocInit() are reported and
 * skipped (as iocsh).
 *
 * The IOC object is created at the first dbLoadDatabase, dbLoadRecords or
 * iocInit: ports and other EPICS_* settings must be set before that.
 */
#include <functional>
#include <string>
#include <vector>

namespace paras {

class Ioc;

/**
 * @brief Expand $(NAME), ${NAME} and $(NAME=default) from the environment.
 *
 * An unset variable without default becomes empty and is named in `missing`.
 */
std::string expandEnvironment(const std::string& text, std::vector<std::string>* missing = 0);

/**
 * @brief Split one iocsh line into command and arguments.
 *
 * False with `error` on a syntax error. A blank or comment line gives no
 * arguments.
 */
bool parseStartupLine(const std::string& line, std::vector<std::string>& arguments, std::string& error);

/**
 * @brief What the st.cmd runner calls back: making the IOC and the
 *        application's own commands.
 */
struct StartupHooks
{
    /**
     * @brief Make the IOC (called once, at the first command that needs it).
     */
    std::function<Ioc*()> makeIoc;
    /** @brief Run an IOC shell command after iocInit(); returns its status. */
    std::function<int(Ioc&, const std::vector<std::string>&)> shellCommand;
};

/**
 * @brief Run a start-up script.
 *
 * Returns true when the IOC was started (iocInit) and every command succeeded;
 * *ioc is the IOC (may be set even on failure).
 */
bool runStartupScript(const std::string& path, const StartupHooks& hooks, Ioc*& ioc);

} // namespace paras

#endif // PARAS_FRAMEWORK_STARTUP_H
