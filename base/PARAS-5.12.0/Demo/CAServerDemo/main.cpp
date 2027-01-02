// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file main.cpp
 * @brief CAServerDemo: a PARAS IOC served over Channel Access only.
 *
 *   CAServerDemo [database.db] [support.dbd]
 *
 * Built with PARAS_PROTO_CA=y (config/ca.config). Records are processed by
 * PARASIOC as in PVAServerDemo; every monitor event (MDEL/ADEL, alarm) is
 * forwarded through paras::MonitorFanout to the CA server.
 *
 * Start-up follows PVAServerDemo on every OS:
 *   Linux     main() runs the IOC; Ctrl-C, SIGTERM or the shell's exit stop it
 *   FreeRTOS  main() loads the database, starts FreeRTOS+TCP and the
 *             scheduler; a task waits for the network, then starts the CA
 *             server and the scanner (BZ10V2 or the POSIX/libslirp simulator)
 *   uC/OS-III the start-up task starts the CA server and the scanner
 *   RTEMS     Init (Demo/PVAServerDemo/rtems_init.c) brings up libbsd and
 *             calls main() with the unpacked database and DBD
 *
 * CA server settings: build time on every OS (PARAS_CA_SERVER_PORT,
 * PARAS_CA_BEACON_PORT, PARAS_CA_BEACON_ADDRESS, PARAS_CA_MAX_CIRCUITS,
 * PARAS_CA_TASK_STACK_BYTES, PARAS_CA_MAX_ARRAY_BYTES); on Linux the EPICS
 * environment variables override them:
 *   EPICS_CA_SERVER_PORT, EPICS_CA_REPEATER_PORT,
 *   EPICS_CAS_BEACON_ADDR_LIST (space separated), EPICS_CA_MAX_ARRAY_BYTES
 */
#include "CAServer.h"
#include "CAShell.h"
#include "DBParser.h"
#include "DeviceSupportDBD.h"
#include "MonitorFanout.h"
#include "OSALConfig.h"
#include "PARASIOC.h"
#include "PARASRegisterRecordDeviceDriver.h"
#include "PVALog.h"
#include "PVDatabase.h"
#include "paras_config.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#if !PARAS_PROTO_CA
#error "CAServerDemo needs PARAS_PROTO_CA=y (make PARAS_CONFIG=config/ca.config)"
#endif

#ifndef PARAS_CA_SERVER_PORT
#define PARAS_CA_SERVER_PORT 5064
#endif
#ifndef PARAS_CA_BEACON_PORT
#define PARAS_CA_BEACON_PORT 5065
#endif
#ifndef PARAS_CA_BEACON_ADDRESS
#define PARAS_CA_BEACON_ADDRESS "255.255.255.255"
#endif

// ===========================================================================
// The IOC: database, record processing, monitor fan-out, CA server
// ===========================================================================

namespace {

/** @brief The CA settings chosen at build time (PARAS_CA_* macros). */
paras::ca::CAServerConfig buildTimeConfig()
{
    paras::ca::CAServerConfig c;
    c.serverPort = PARAS_CA_SERVER_PORT;
    c.beaconPort = PARAS_CA_BEACON_PORT;
    c.beaconAddresses.assign(1, PARAS_CA_BEACON_ADDRESS);
    return c;
}

/** @brief A CA-only IOC: database, IOC core, monitor fan-out and CA server. */
struct CaIoc
{
    PVDatabase database;
    PARASIOC ioc;
    paras::MonitorFanout fanout;
    paras::ca::CAServer server;

    /** @brief The parts, with the CA server configured by `config`. */
    explicit CaIoc(const paras::ca::CAServerConfig& config)
        : database(), ioc(database), fanout(), server(database, ioc, config)
    {
    }
};

CaIoc* g_ioc = 0;

/**
 * @brief Register supports, load the DBD and the database, and connect
 *        monitors.
 *
 * Runs before any task (and, on FreeRTOS, before the scheduler).
 */
bool loadIoc(CaIoc& app, const char* dbFile, const char* dbdFile, const char* program)
{
    if(!PARAS_registerRecordDeviceDriver())
    {
        PVA_LOG(LogLevel::ERROR, "Failed to register record/device support");
        return false;
    }
    if(!PARAS_loadDeviceSupportDBD(dbdFile))
    {
        PVA_LOG(LogLevel::ERROR, "Failed to load device-support DBD '%s'; usage: %s <database.db> <file.dbd>",
                dbdFile, program);
        return false;
    }
    DBParser parser;
    std::vector<DBRecordDef> defs;
    if(!parser.parseFile(dbFile, defs) || !app.ioc.loadRecords(defs))
    {
        PVA_LOG(LogLevel::ERROR, "Failed to load database %s", dbFile);
        return false;
    }
    PVA_LOG(LogLevel::INFO, "PARAS IOC database loaded: %u records", (unsigned)defs.size());

    /* Listeners before scanning starts, as MonitorFanout requires. */
    CaIoc* self = &app;
    app.fanout.addListener([self](const std::string& name, const TypeDef&, const PVValue&,
                                  uint64_t, uint16_t eventMask)
                           { self->server.onRecordUpdate(name, eventMask); });
    app.fanout.attach(app.ioc);
    return true;
}

/**
 * @brief Open the CA sockets, then start record processing.
 *
 * Needs the network.
 */
bool startIoc(CaIoc& app)
{
    if(!app.server.start())
    {
        PVA_LOG(LogLevel::ERROR, "Failed to start the CA server");
        return false;
    }
    if(!app.ioc.startScanner())
    {
        PVA_LOG(LogLevel::ERROR, "Failed to start the PARAS scanner");
        app.server.stop();
        return false;
    }
    PVA_LOG(LogLevel::INFO, "CA server and scanner started");
    return true;
}

} // namespace

// ===========================================================================
// Linux
// ===========================================================================
#if OSAL_TARGET_OS == OSAL_OS_LINUX

#include <chrono>
#include <csignal>
#include <sstream>
#include <thread>
#include <pthread.h>
#if PARAS_SHELL
#include "../../Shell/Console/LinuxConsole.h"
#include "../../Shell/IOCShell.h"
#include "../../Shell/IOCCommands.h"
#endif

namespace {

std::atomic<bool> g_shutdown(false);

/** @brief The environment variable `name` as a number, or `fallback`. */
unsigned envNumber(const char* name, unsigned fallback)
{
    const char* v = std::getenv(name);
    if(v == 0 || *v == '\0')
        return fallback;
    char* end = 0;
    const unsigned long n = std::strtoul(v, &end, 10);
    return (end != v && *end == '\0' && n > 0) ? static_cast<unsigned>(n) : fallback;
}

/**
 * @brief The CA server settings: the build's defaults, then
 *        EPICS_CA_SERVER_PORT, EPICS_CA_REPEATER_PORT (beacons),
 *        EPICS_CA_MAX_ARRAY_BYTES and EPICS_CAS_BEACON_ADDR_LIST from the
 *        environment.
 */
paras::ca::CAServerConfig configFromEnvironment()
{
    paras::ca::CAServerConfig c = buildTimeConfig();
    c.serverPort = static_cast<uint16_t>(envNumber("EPICS_CA_SERVER_PORT", c.serverPort));
    c.beaconPort = static_cast<uint16_t>(envNumber("EPICS_CA_REPEATER_PORT", c.beaconPort));
    c.maxArrayBytes = envNumber("EPICS_CA_MAX_ARRAY_BYTES", c.maxArrayBytes);
    if(const char* list = std::getenv("EPICS_CAS_BEACON_ADDR_LIST"))
    {
        c.beaconAddresses.clear();
        std::istringstream in(list);
        std::string address;
        while(in >> address)
            c.beaconAddresses.push_back(address);
    }
    return c;
}

} // namespace

/**
 * @brief Linux: load the database and DBD (arguments, or the test database),
 *        start the servers and the shell; SIGINT/SIGTERM (or the shell's exit)
 *        stop the IOC.
 */
int main(int argc, char** argv)
{
    const char* dbFile  = (argc > 1) ? argv[1] : "Demo/db/paras_ioc_test.db";
    const char* dbdFile = (argc > 2) ? argv[2] : PARAS_DEFAULT_DBD;

    static CaIoc app(configFromEnvironment());
    g_ioc = &app;
    if(!loadIoc(app, dbFile, dbdFile, argv[0]) || !startIoc(app))
        return EXIT_FAILURE;

#if PARAS_SHELL
    static paras::shell::LinuxConsole shellConsole;
    static paras::shell::CommandRegistry shellCommands;
    static paras::shell::IOCShell iocShell(shellConsole, shellCommands);
    iocShell.registerBuiltins(PARAS_VERSION_TEXT);
    iocShell.setShutdownHandler([]() { g_shutdown.store(true); });
    paras::shell::registerIOCCommands(shellCommands, app.ioc);
    paras::ca::registerCACommands(shellCommands, app.server);
    std::thread shellThread([]()
    {
        ::pthread_setname_np(::pthread_self(), "PARASShell");
        iocShell.run();
    });
#endif
    struct SignalHandler { static void onSignal(int) { g_shutdown.store(true); } };
    std::signal(SIGINT, &SignalHandler::onSignal);
    std::signal(SIGTERM, &SignalHandler::onSignal);

    while(!g_shutdown.load())
        std::this_thread::sleep_for(std::chrono::milliseconds(100));

    PVA_LOG(LogLevel::INFO, "IOC shutdown requested; stopping scanner and CA server");
    app.ioc.stopScanner();
    app.server.stop();
#if PARAS_SHELL
    shellThread.detach();   // blocked on stdin; the process exits next
#endif
    return EXIT_SUCCESS;
}

// ===========================================================================
// FreeRTOS (BZ10V2 / POSIX + libslirp simulator)
// ===========================================================================
#elif OSAL_TARGET_OS == OSAL_OS_FREERTOS

extern "C" {
#include "FreeRTOS.h"
#include "task.h"
}
#include "FreeRTOSNetworkSupport.h"
#include "OSALTime.h"

#if PARAS_SHELL
#include "../../Shell/Console/FreeRTOSConsole.h"
#include "../../Shell/IOCShell.h"
#include "../../Shell/IOCCommands.h"
#endif

#ifndef PARAS_CA_APP_TASK_STACK
#define PARAS_CA_APP_TASK_STACK (configMINIMAL_STACK_SIZE * 4)
#endif
#ifndef PARAS_SHELL_TASK_STACK
#define PARAS_SHELL_TASK_STACK (configMINIMAL_STACK_SIZE * 8)
#endif
#ifndef PARAS_SHELL_TASK_PRIORITY
#define PARAS_SHELL_TASK_PRIORITY (tskIDLE_PRIORITY + 1)
#endif

/**
 * @brief Board hook, as in PVAServerDemo: set the IOC clock once the network is
 *        up, before the IOC starts.
 *
 * The POSIX simulator's clock comes from the host.
 */
extern "C" __attribute__((weak)) void paras_time_init(void)
{
}

#if PARAS_SHELL
/** @brief The shell on its own task (FreeRTOS). */
static void IOCShellTask(void*)
{
    static paras::shell::FreeRTOSConsole shellConsole;
    static paras::shell::CommandRegistry shellCommands;
    static paras::shell::IOCShell iocShell(shellConsole, shellCommands);
    iocShell.registerBuiltins(PARAS_VERSION_TEXT);
    paras::shell::registerIOCCommands(shellCommands, g_ioc->ioc);
    paras::ca::registerCACommands(shellCommands, g_ioc->server);
    iocShell.run();
    shellConsole.write("IOC shell stopped; the IOC keeps running\n");
    vTaskDelete(nullptr);
}
#endif

/**
 * @brief Created before the scheduler starts; runs once the scheduler does.
 *
 * The CA server's own tasks keep running after this task ends.
 */
static void CAApplicationTask(void*)
{
    PVA_LOG(LogLevel::INFO, "CA task waiting for FreeRTOS network...");
    while(!FreeRTOSNetworkIsUp())
        vTaskDelay(pdMS_TO_TICKS(100));
    PVA_LOG(LogLevel::INFO, "FreeRTOS network is UP");

    paras_time_init();
    if(!pva::osal::timeAvailable())
    {
        PVA_LOG(LogLevel::WARN, "WARNING: IOC clock not set. Records keep timestamp 0 until the clock\n"
                "         is set (paras_time_init(), setTimeProvider() or timeSet).");
    }

    if(!startIoc(*g_ioc))
    {
        vTaskDelete(nullptr);
        return;
    }
#if PARAS_SHELL
    if(xTaskCreate(IOCShellTask, "IOCShell", PARAS_SHELL_TASK_STACK,
                   nullptr, PARAS_SHELL_TASK_PRIORITY, nullptr) != pdPASS)
        PVA_LOG(LogLevel::ERROR, "Failed to create IOC shell task");
#endif
    vTaskDelete(nullptr);
}

/**
 * @brief FreeRTOS: load the database and DBD, bring up the network, create the
 *        application task, start the scheduler.
 */
int main(int argc, char** argv)
{
    const char* dbFile  = (argc > 1) ? argv[1] : "Demo/db/paras_ioc_test.db";
    const char* dbdFile = (argc > 2) ? argv[2] : PARAS_DEFAULT_DBD;

    static CaIoc app(buildTimeConfig());
    g_ioc = &app;
    if(!loadIoc(app, dbFile, dbdFile, argv[0]))
        return EXIT_FAILURE;

    /* FreeRTOS+TCP must be initialised before the scheduler starts. */
    if(FreeRTOSNetworkInit() != 0)
    {
        PVA_LOG(LogLevel::ERROR, "FreeRTOS network initialization failed");
        return EXIT_FAILURE;
    }
    if(xTaskCreate(CAApplicationTask, "CAServer", PARAS_CA_APP_TASK_STACK,
                   nullptr, tskIDLE_PRIORITY + 1, nullptr) != pdPASS)
    {
        PVA_LOG(LogLevel::ERROR, "Failed to create CA server task");
        return EXIT_FAILURE;
    }
    PVA_LOG(LogLevel::INFO, "Starting FreeRTOS scheduler");
    vTaskStartScheduler();
    PVA_LOG(LogLevel::ERROR, "vTaskStartScheduler returned");
    return EXIT_FAILURE;
}

// ===========================================================================
// uC/OS-III
// ===========================================================================
#elif OSAL_TARGET_OS == OSAL_OS_UCOS3

extern "C" {
#include "os.h"
}
#include "OSALTask.h"
#include "OSALTime.h"
#if PARAS_SHELL
#include "../../Shell/Console/FreeRTOSConsole.h"   /* RtosConsole */
#include "../../Shell/IOCShell.h"
#include "../../Shell/IOCCommands.h"
#endif

#ifndef PARAS_UCOS_APP_PRIO
#define PARAS_UCOS_APP_PRIO 5u
#endif
#ifndef PARAS_UCOS_APP_STACK_WORDS
#define PARAS_UCOS_APP_STACK_WORDS 8192u
#endif

extern "C" __attribute__((weak)) void paras_time_init(void)
{
}

static OS_TCB  g_appTcb;
static CPU_STK g_appStack[PARAS_UCOS_APP_STACK_WORDS];

#if PARAS_SHELL
/** @brief The shell on its own task (uC/OS-III). */
static void startIOCShell()
{
    pva::osal::ITask* task = pva::osal::createTask(
        []()
        {
            static paras::shell::RtosConsole shellConsole;
            static paras::shell::CommandRegistry shellCommands;
            static paras::shell::IOCShell iocShell(shellConsole, shellCommands);
            iocShell.registerBuiltins(PARAS_VERSION_TEXT);
            paras::shell::registerIOCCommands(shellCommands, g_ioc->ioc);
    paras::ca::registerCACommands(shellCommands, g_ioc->server);
            iocShell.run();
            shellConsole.write("IOC shell stopped; the IOC keeps running\n");
        },
        "IOCShell",
        64u * 1024u);
    if(task == nullptr || !task->startDetached())
        PVA_LOG(LogLevel::ERROR, "Failed to start the IOC shell task");
    delete task;
}
#endif

/**
 * @brief The application task (uC/OS-III): start the tick, set the clock, start
 *        the servers (the database was loaded in main) and the shell.
 */
static void UcosApplicationTask(void*)
{
    OS_ERR err;
    CPU_Init();
    OS_CPU_SysTickInit();
#if OS_CFG_SCHED_ROUND_ROBIN_EN > 0u
    OSSchedRoundRobinCfg(DEF_ENABLED, 0u, &err);
#endif
    paras_time_init();
    if(!pva::osal::timeAvailable())
        PVA_LOG(LogLevel::WARN, "WARNING: IOC clock not set; records keep timestamp 0");
    if(startIoc(*g_ioc))
    {
#if PARAS_SHELL
        startIOCShell();
#endif
    }
    /* The CA server runs in its own tasks; this one only idles. */
    for(;;)
        OSTimeDly(OS_CFG_TICK_RATE_HZ, OS_OPT_TIME_DLY, &err);
}

/**
 * @brief uC/OS-III: load the database and DBD, OSInit, create the application
 *        task, OSStart.
 */
int main(int argc, char** argv)
{
    const char* dbFile  = (argc > 1) ? argv[1] : "Demo/db/paras_ioc_test.db";
    const char* dbdFile = (argc > 2) ? argv[2] : PARAS_DEFAULT_DBD;

    static CaIoc app(buildTimeConfig());
    g_ioc = &app;
    if(!loadIoc(app, dbFile, dbdFile, argv[0]))
        return EXIT_FAILURE;

    OS_ERR err;
    OSInit(&err);
    if(err != OS_ERR_NONE)
    {
        std::printf("OSInit failed (%d)\n", (int)err);   /* kernel not running: no log lock */
        return EXIT_FAILURE;
    }
    OSTaskCreate(&g_appTcb, (CPU_CHAR*)"PARAS CA", UcosApplicationTask, 0,
                 (OS_PRIO)PARAS_UCOS_APP_PRIO, &g_appStack[0],
                 PARAS_UCOS_APP_STACK_WORDS / 10u, PARAS_UCOS_APP_STACK_WORDS,
                 0u, 0u, 0, (OS_OPT)(OS_OPT_TASK_STK_CHK | OS_OPT_TASK_STK_CLR), &err);
    if(err != OS_ERR_NONE)
    {
        std::printf("OSTaskCreate failed (%d)\n", (int)err);
        return EXIT_FAILURE;
    }
    OSStart(&err);
    std::printf("OSStart returned (%d)\n", (int)err);
    return EXIT_FAILURE;
}

// ===========================================================================
// RTEMS (Init in Demo/PVAServerDemo/rtems_init.c calls main())
// ===========================================================================
#elif OSAL_TARGET_OS == OSAL_OS_RTEMS

#include "OSALTask.h"
#include "OSALTime.h"
#if PARAS_SHELL
#include "../../Shell/Console/LinuxConsole.h"   /* stdin/stdout; blocks in the kernel */
#include "../../Shell/IOCShell.h"
#include "../../Shell/IOCCommands.h"
#endif

extern "C" __attribute__((weak)) void paras_time_init(void)
{
}

/**
 * @brief Set by the shell's `exit`; main() then stops the IOC and returns, and
 *        Init ends RTEMS (QEMU started with -no-reboot exits).
 */
static std::atomic<bool> g_rtemsShutdownRequested(false);

/**
 * @brief RTEMS, called from Init (rtems_init.c): load /paras/ioc.db and the
 *        DBD, serve until stopped.
 */
int main(int argc, char** argv)
{
    const char* dbFile  = (argc > 1) ? argv[1] : "/paras/ioc.db";
    const char* dbdFile = (argc > 2) ? argv[2] : "/paras/parasSupport.dbd";

    static CaIoc app(buildTimeConfig());
    g_ioc = &app;
    if(!loadIoc(app, dbFile, dbdFile, argv[0]))
        return EXIT_FAILURE;
    paras_time_init();
    if(!pva::osal::timeAvailable())
        PVA_LOG(LogLevel::WARN, "WARNING: IOC clock not set; records keep timestamp 0 (use timeSet)");
    if(!startIoc(app))
        return EXIT_FAILURE;

#if PARAS_SHELL
    pva::osal::ITask* task = pva::osal::createTask(
        []()
        {
            static paras::shell::LinuxConsole shellConsole;
            static paras::shell::CommandRegistry shellCommands;
            static paras::shell::IOCShell iocShell(shellConsole, shellCommands);
            iocShell.registerBuiltins(PARAS_VERSION_TEXT);
            iocShell.setShutdownHandler([]() { g_rtemsShutdownRequested.store(true); });
            paras::shell::registerIOCCommands(shellCommands, g_ioc->ioc);
    paras::ca::registerCACommands(shellCommands, g_ioc->server);
            iocShell.run();
        },
        "IOCShell",
        64u * 1024u);
    if(task == nullptr || !task->startDetached())
        PVA_LOG(LogLevel::ERROR, "Failed to start the IOC shell task");
    delete task;
#endif

    while(!g_rtemsShutdownRequested.load())
        pva::osal::sleepMilliseconds(200);

    PVA_LOG(LogLevel::INFO, "IOC shutdown requested; stopping scanner and CA server");
    app.ioc.stopScanner();
    app.server.stop();
    return EXIT_SUCCESS;
}

#else
#error "CAServerDemo: no start-up code for this OSAL_TARGET_OS"
#endif
