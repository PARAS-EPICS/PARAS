/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_FRAMEWORK_IOC_H
#define PARAS_FRAMEWORK_IOC_H
/**
 * @file ParasIoc.h
 * @brief PARAS-FRAMEWORK: the IOC as one object (EPICS iocInit / softIoc in a
 *        class).
 *
 *     #include \<paras/ParasIoc.h>
 *     int main(int argc, char** argv)
 *     {
 *         paras::Ioc ioc;                          // ports from EPICS_* env
 *         ioc.addModule(PARAS_MODULE_REF(mydev));  // optional support modules
 *         ioc.loadDatabase("linac.db", "P=LINAC:,N=1");
 *         if(!ioc.start()) return 1;               // = iocInit
 *         return ioc.run();                        // shell until exit / Ctrl+C
 *     }
 *
 * or, for a standard IOC with command-line arguments, paras::iocMain().
 *
 * Order (as in EPICS): device support (built-in + modules + extra .dbd
 * files), then databases (accumulated, macros expanded), then start(), which
 * initializes every record once and opens the protocol servers selected at
 * build time (pvAccess and/or Channel Access). run() serves the IOC shell
 * and returns when the shell's `exit`, SIGINT or SIGTERM (Linux) or
 * requestShutdown() ends it, after stopping the IOC.
 *
 * On FreeRTOS and uC/OS-III, call start() and run() from a task, once the
 * network is up (see Demo/CAPVAServerDemo for the scheduler start-up).
 */
#include "paras_config.h"
#include "ParasModule.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#if PARAS_PROTO_CA
#include "CAServer.h"
#endif

class PARASIOC;
class PVDatabase;
namespace paras { class MonitorFanout; }
namespace paras { namespace shell { class CommandRegistry; } }

namespace paras {

/**
 * @brief An IOC's settings: PVA and CA ports and limits, the board file, the
 *        shell, and the start-up script options.
 */
struct IocConfig
{
    /** @brief pvAccess TCP and UDP (search) ports. */
    uint16_t pvaTcpPort;
    uint16_t pvaUdpPort;
#if PARAS_PROTO_CA
    /** @brief Channel Access server settings. */
    ca::CAServerConfig ca;
#endif
    /** @brief Serve the IOC shell from run() (needs PARAS_SHELL=y). */
    bool shell;
    /** @brief Banner and `version` text of the shell. */
    std::string versionText;

    /**
     * @brief Build-time defaults (the PARAS_PVA_ and PARAS_CA_ port macros).
     */
    IocConfig();
    /**
     * @brief Defaults overridden by EPICS_PVA_SERVER_PORT,
     *        EPICS_PVA_BROADCAST_PORT, EPICS_CA_SERVER_PORT,
     *        EPICS_CA_REPEATER_PORT, EPICS_CAS_BEACON_ADDR_LIST and
     *        EPICS_CA_MAX_ARRAY_BYTES.
     */
    static IocConfig fromEnvironment();
};

/**
 * @brief The steps an IOC program goes through (iocMain does them in order):
 *   1. Ioc ioc;              create
 *   2. ioc.addModule(...)    support modules: record types, device support,
 *                            drivers, st.cmd commands
 *   3. run the start-up script: dbLoadDatabase, board file, dbLoadRecords,
 *      iocInit (records initialised, drivers started, servers up)
 *   4. run() until the program is told to exit (the shell's "exit", SIGTERM)
 */
class Ioc
{
public:
    explicit Ioc(const IocConfig& config = IocConfig::fromEnvironment());
    ~Ioc();
    Ioc(const Ioc&) = delete;
    Ioc& operator=(const Ioc&) = delete;

    /* ---- 1. Device support (before loadDatabase/start) ----------------- */
    /** @brief Add a support module (PARAS_MODULE_REF(name)). */
    bool addModule(const Module& module);
    /**
     * @brief Load an extra .dbd file (device() lines).
     *
     * The framework's own mappings are loaded automatically; use this for
     * module .dbd files.
     */
    bool loadDbd(const std::string& path);
    /**
     * @brief Load a board file (docs/HAL.md) and create its drivers ("driver =
     *        \<type> \<instance>"); records then reach them with DTYP "Driver".
     *
     * Needs PARAS_DRIVER (a HAL backend for the target).
     */
    bool loadBoard(const std::string& path);

    // ---- 2. Records (before start) ----
    /**
     * @brief Databases accumulate and are initialized together by start().
     *        macros: "P=LINAC:,R=CAV1" ($(P) and ${P} are replaced;
     *        $(X=default) gives a default).
     *
     * An undefined macro without default is an error.
     */
    bool loadDatabase(const std::string& path, const std::string& macros = std::string());
    bool loadDatabaseText(const std::string& text, const std::string& macros = std::string(),
                          const std::string& sourceName = "<text>");

    /**
     * @brief Access security (EPICS asSetFilename / asSetSubstitutions): the
     *        .acf loaded by start(), with its macros ("P=LINAC:").
     *
     * Without it every client may read and write. A file that does not load
     * stops start(). IOC/AccessSecurity.h has the rules;
     * docs/ACCESS_SECURITY.md.
     */
    bool setAccessSecurityFile(const std::string& path, const std::string& macros = std::string());
    /** @brief The same from text (an image without a file system). */
    bool setAccessSecurityText(const std::string& text, const std::string& macros = std::string());

    /* ---- 3. Run ------------------------------------------------------------ */
    /**
     * @brief iocInit: initialize the records, start the protocol servers and
     *        the scanner.
     *
     * False (and nothing left running) on any error.
     */
    bool start();
    /**
     * @brief Serve the shell (if enabled) and wait for shutdown; then stop().
     *
     * Returns the process exit code (0 = clean).
     */
    int run();
    /** @brief Ask run() to return (any thread; also the shell's `exit`). */
    void requestShutdown();
    /**
     * @brief Stop scanner and servers.
     *
     * Idempotent.
     */
    void stop();

    bool started() const;
    std::size_t recordCount() const;
    uint16_t pvaTcpPort() const;   ///< 0 without pvAccess
    uint16_t caTcpPort() const;    ///< 0 without Channel Access
    const IocConfig& config() const;

    /* ---- Access for applications and modules ----------------------------- */
    PARASIOC& core();
    PVDatabase& database();
    MonitorFanout& monitors();
#if PARAS_SHELL
    /** @brief Add your own shell commands before run(). */
    shell::CommandRegistry& shellCommands();
#endif

    // ---- Start-up commands (st.cmd, before iocInit) ----
    /**
     * @brief EPICS lets an application's iocsh commands run anywhere in st.cmd;
     *        a PARAS start-up script runs only its own commands before iocInit
     *        (see ParasStartup.h).
     *
     * An application adds the commands that must run before iocInit here, e.g.
     * a sequencer's seqLoad, which reads a definition and loads the records
     * that publish it:
     */
    //
    //     ioc.addStartupCommand("seqLoad", "seqLoad FILE [MACROS]",
    //         [](const std::vector<std::string>& args) { ... return 0; });
    //
    // The handler gets the arguments with args[0] = the name; a nonzero
    // result stops the script, as a failing dbLoadRecords does. Add them in
    // the iocMain setup function (it runs when the script first needs the
    // IOC). False if the name is taken or is one of the script's own.
    typedef std::function<int(const std::vector<std::string>&)> StartupCommand;
    bool addStartupCommand(const std::string& name, const std::string& usage, const StartupCommand& handler);
    /**
     * @brief Run start-up command args[0]: false if there is none of that name
     *        (case-sensitive, as the script's own commands); else its result.
     */
    bool runStartupCommand(const std::vector<std::string>& args, int& result);
    /** @brief Names and usage of the start-up commands added. */
    std::vector<std::pair<std::string, std::string> > startupCommands() const;

    /**
     * @brief Macro expansion used by loadDatabase (exposed for tools and
     *        tests).
     */
    static bool expandMacros(const std::string& text, const std::string& macros,
                             std::string& out, std::string* error = 0);

    struct Impl;
private:
    std::unique_ptr<Impl> impl_;
};

/**
 * @brief A standard IOC program:
 *   prog [-d file.dbd]... [-m "P=..,R=.."] [--no-shell] db-file...
 * (a -m applies to the db files after it). `setup` runs after the built-in
 * support is in place and before the databases are loaded: add modules or
 * shell commands there. Returns the exit code for main().
 */
int iocMain(int argc, char** argv, const std::function<bool(Ioc&)>& setup = std::function<bool(Ioc&)>());

} // namespace paras

#endif // PARAS_FRAMEWORK_IOC_H
