// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file main.cpp
 * @brief PVAServerDemo: the PARAS IOC with the pvAccess server (and the IOC
 *        shell when PARAS_SHELL is on), the program most targets boot.
 *
 *   PVAServerDemo [database.db] [support.dbd]
 *   default: Demo/db/paras_ioc_test.db and the DBD generated for this
 *   build's component selection (make OS=LINUX pvaserver)
 *
 * One source for every OS; each #if block below is the start-up of one:
 *   Linux     main(); the shell runs in its own thread (or, built without
 *             it, Ctrl-C / SIGTERM stops the IOC)
 *   FreeRTOS  main() creates PVAApplicationTask and starts the scheduler;
 *             the network comes up first, then the IOC
 *   uC/OS-III main() runs OSInit, creates the application task, OSStart
 *   RTEMS     main() from the RTEMS Init task; the shell in its own task
 *   Zephyr    database and DBD are compiled in (no file system)
 *
 * Then the same steps everywhere: register record and device support,
 * load the DBD and the database, start the PVA server (TCP 5075, UDP
 * 5076), start the shell, run until stopped.
 *
 * paras_time_init() is weak: a board defines it to set the clock (SNTP,
 * RTC) before records get timestamps.
 */
#include "PVAServerDemo.h"
#include "PARASRegisterRecordDeviceDriver.h"
#include "DeviceSupportDBD.h"
#include "PVALog.h"
#include "paras_config.h"

#include <cstdlib>
#include <cstdio>
#include <atomic>
#include <chrono>
#include <thread>

#if OSAL_TARGET_OS == OSAL_OS_LINUX
#include <csignal>
#include <pthread.h>
#if PARAS_SHELL
#include "../../Shell/Console/LinuxConsole.h"
#include "../../Shell/IOCShell.h"
#include "../../Shell/IOCCommands.h"
#endif
#endif

#if OSAL_TARGET_OS == OSAL_OS_FREERTOS

extern "C" {

#include "FreeRTOS.h"
#include "task.h"

}

#include "FreeRTOSNetworkSupport.h"
#include "OSALTime.h"

/*
 * Board hook: set the IOC clock once the network is up, before the IOC
 * starts (PINI records are processed at start and take their timestamp
 * then). Implement it in the application, e.g.:
 *
 *   extern "C" void paras_time_init(void)
 *   {
 *       pva::osal::setCurrentTime(timeFromSntpOrRtc());      // once, or
 *       pva::osal::setTimeProvider(&readFpgaTimestamp, 0);   // every read
 *   }
 *
 * The default does nothing. The FreeRTOS POSIX simulator needs no hook:
 * its clock comes from the host.
 */
extern "C" __attribute__((weak)) void paras_time_init(void)
{
}

#if PARAS_SHELL
#include "../../Shell/Console/FreeRTOSConsole.h"
#include "../../Shell/IOCShell.h"
#include "../../Shell/IOCCommands.h"

/*
 * IOC shell on FreeRTOS: its own task, below the PVA server's priority.
 * FreeRTOSConsole polls for input and yields, so the shell never blocks
 * the scheduler. `exit` ends only the shell task; the IOC keeps running.
 */
#ifndef PARAS_SHELL_TASK_STACK
#define PARAS_SHELL_TASK_STACK (configMINIMAL_STACK_SIZE * 8)
#endif
#ifndef PARAS_SHELL_TASK_PRIORITY
#define PARAS_SHELL_TASK_PRIORITY (tskIDLE_PRIORITY + 1)
#endif

/**
 * @brief The shell task (FreeRTOS): the prompt loop with the IOC commands.
 *
 * When the shell stops, the IOC keeps running.
 */
static void IOCShellTask(void *pvParameter)
{
    PVAServerDemo *server = static_cast<PVAServerDemo *>(pvParameter);

    static paras::shell::FreeRTOSConsole shellConsole;
    static paras::shell::CommandRegistry shellCommands;
    static paras::shell::IOCShell iocShell(shellConsole, shellCommands);

    iocShell.registerBuiltins(PARAS_VERSION_TEXT);
    paras::shell::registerIOCCommands(shellCommands, server->getPARASIOC());

    iocShell.run();

    shellConsole.write("IOC shell stopped; the IOC keeps running\n");
    vTaskDelete(nullptr);
}

/** @brief Start the shell on its own task (FreeRTOS). */
static void startIOCShell(PVAServerDemo *server)
{
    if(xTaskCreate(IOCShellTask, "IOCShell", PARAS_SHELL_TASK_STACK,
                   server, PARAS_SHELL_TASK_PRIORITY, nullptr) != pdPASS)
    {
        PVA_LOG(LogLevel::ERROR, "Failed to create IOC shell task");
    }
}
#endif /* PARAS_SHELL */


/**
 * @brief ============================================================ FreeRTOS
 *        PVA application task
 *        ============================================================
 *
 * This task is created before the scheduler starts.
 * Its code executes after vTaskStartScheduler().
 */
static void PVAApplicationTask(void *pvParameter)
{
    PVAServerDemo *server =
        static_cast<PVAServerDemo *>(pvParameter);

    if(server == nullptr)
    {
        vTaskDelete(nullptr);
        return;
    }

    /*
     * Wait until FreeRTOS+TCP reports that the network is up.
     */
    PVA_LOG(
        LogLevel::INFO,
        "PVA task waiting for FreeRTOS network...");

    while(!FreeRTOSNetworkIsUp())
    {
        vTaskDelay(pdMS_TO_TICKS(100));
    }

    PVA_LOG(
        LogLevel::INFO,
        "FreeRTOS network is UP");

    /*
     * Set the clock before the IOC starts, so PINI records get a timestamp.
     */
    paras_time_init();
    if(!pva::osal::timeAvailable())
    {
        PVA_LOG(LogLevel::WARN,"WARNING: IOC clock not set. Records keep timestamp 0 until the clock\n"
                    "         is set (paras_time_init(), setTimeProvider() or timeSet), and\n"
                    "         PINI records until they next process.");
    }

    /*
     * Network is now ready.
     *
     * It is safe for the PVA OSAL socket layer to create
     * and bind the UDP/TCP sockets.
     */
    if(!server->start(5075, 5076))
    {
        PVA_LOG(
            LogLevel::ERROR,
            "Failed to start PVA server");

        vTaskDelete(nullptr);
        return;
    }

    PVA_LOG(
        LogLevel::INFO,
        "PVA Server started");

#if PARAS_SHELL
    startIOCShell(server);
#endif

    /*
     * Enter PVA server processing loop.
     */
    server->run();

    /*
     * Normally run() is long-lived.
     */
    vTaskDelete(nullptr);
}

#endif /* OSAL_OS_FREERTOS */


/*
 * ============================================================
 * Main
 * ============================================================
 */
#if OSAL_TARGET_OS == OSAL_OS_UCOS3

/*
 * ========================================================
 * uC/OS-III
 * ========================================================
 */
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

/* Start-up task priority (uC/OS-III: 0 highest). Above the PARAS tasks so
 * start-up finishes before they run; it then drops to PARAS_UCOS_TASK_PRIO
 * to run the server loop. */
#ifndef PARAS_UCOS_APP_PRIO
#define PARAS_UCOS_APP_PRIO 5u
#endif
#ifndef PARAS_UCOS_TASK_PRIO
#define PARAS_UCOS_TASK_PRIO 10u
#endif
#ifndef PARAS_UCOS_APP_STACK_WORDS
#define PARAS_UCOS_APP_STACK_WORDS 8192u
#endif

/* Board hook: set the IOC clock before the IOC starts (see docs/TIMESTAMP.md).
 * The simulator needs none: its clock comes from the host. */
extern "C" __attribute__((weak)) void paras_time_init(void)
{
}

static OS_TCB  g_appTcb;
static CPU_STK g_appStack[PARAS_UCOS_APP_STACK_WORDS];

#if PARAS_SHELL
/**
 * @brief Start the shell on its own PARAS task (uC/OS-III); the console polls
 *        the UART and yields.
 */
static void startIOCShell(PVAServerDemo *server)
{
    /* Shell in its own PARAS task; RtosConsole polls and yields. */
    pva::osal::ITask *task = pva::osal::createTask(
        [server]()
        {
            static paras::shell::RtosConsole shellConsole;
            static paras::shell::CommandRegistry shellCommands;
            static paras::shell::IOCShell iocShell(shellConsole, shellCommands);

            iocShell.registerBuiltins(PARAS_VERSION_TEXT);
            paras::shell::registerIOCCommands(shellCommands, server->getPARASIOC());
            iocShell.run();
            shellConsole.write("IOC shell stopped; the IOC keeps running\n");
        },
        "IOCShell",
        64u * 1024u);

    if(task == nullptr || !task->startDetached())
        PVA_LOG(LogLevel::ERROR,"Failed to start the IOC shell task");
    delete task;                     /* detached: the task does not use it */
}
#endif

/**
 * @brief The application task (uC/OS-III): the tick (the first task must start
 *        it), then the server.
 */
static void UcosApplicationTask(void *argument)
{
    PVAServerDemo *server = static_cast<PVAServerDemo *>(argument);
    OS_ERR err;

    /* Required of the first task by uC/OS-III. */
    CPU_Init();
    OS_CPU_SysTickInit();

#if OS_CFG_SCHED_ROUND_ROBIN_EN > 0u
    /* PARAS tasks share one priority: time-slice them. */
    OSSchedRoundRobinCfg(DEF_ENABLED, 0u, &err);
#endif

    paras_time_init();
    if(!pva::osal::timeAvailable())
    {
        PVA_LOG(LogLevel::WARN,"WARNING: IOC clock not set. Records keep timestamp 0 until the clock\n"
                    "         is set (paras_time_init(), setTimeProvider() or timeSet).");
    }

    if(!server->start(5075, 5076))
    {
        PVA_LOG(LogLevel::ERROR,"Failed to start PARAS PVA server");
        for(;;)
            OSTimeDly(OS_CFG_TICK_RATE_HZ, OS_OPT_TIME_DLY, &err);
    }

#if PARAS_SHELL
    startIOCShell(server);
#endif

    /* Run the server loop at the same priority as the other PARAS tasks. */
    OSTaskChangePrio(&g_appTcb, (OS_PRIO)PARAS_UCOS_TASK_PRIO, &err);

    server->run();

    for(;;)
        OSTimeDly(OS_CFG_TICK_RATE_HZ, OS_OPT_TIME_DLY, &err);
}

#endif /* OSAL_OS_UCOS3 */


#if OSAL_TARGET_OS == OSAL_OS_RTEMS

/*
 * ========================================================
 * RTEMS
 * ========================================================
 *
 * RTEMS enters the application in the Init task (rtems_init.c), which
 * brings up libbsd and the network, unpacks the database and DBD into the
 * in-memory file system, and then calls main() with their paths. Init runs
 * at the PARAS task priority, so main() is an ordinary PARAS task here.
 */
#include "OSALTask.h"
#include "OSALTime.h"
#include <atomic>
#if PARAS_SHELL
#include "../../Shell/Console/LinuxConsole.h"   /* stdin/stdout; blocks in the kernel */
#include "../../Shell/IOCShell.h"
#include "../../Shell/IOCCommands.h"
#endif

/* Board hook: set the IOC clock before the IOC starts (see docs/TIMESTAMP.md),
 * e.g. from an RTC or SNTP. Without it, use the shell's timeSet. */
extern "C" __attribute__((weak)) void paras_time_init(void)
{
}

/**
 * @brief Set by the shell's `exit` (or end of console input). main() then stops
 *        the server and returns, and Init ends RTEMS; QEMU started with
 *        -no-reboot exits.
 *
 * Ctrl-C does not stop the target: on a serial console it is just a character,
 * and RTEMS has no process to kill.
 */
static std::atomic<bool> g_rtemsShutdownRequested(false);

#if PARAS_SHELL
/**
 * @brief Start the shell on its own task (RTEMS); console reads block in
 *        termios, so it can use the plain blocking read.
 */
static void startIOCShell(PVAServerDemo *server)
{
    /* Console reads block inside RTEMS (termios), so the shell can use the
     * plain stdin/stdout console in its own PARAS task. */
    pva::osal::ITask *task = pva::osal::createTask(
        [server]()
        {
            static paras::shell::LinuxConsole shellConsole;
            static paras::shell::CommandRegistry shellCommands;
            static paras::shell::IOCShell iocShell(shellConsole, shellCommands);

            iocShell.registerBuiltins(PARAS_VERSION_TEXT);
            iocShell.setShutdownHandler(
                []() { g_rtemsShutdownRequested.store(true); });
            paras::shell::registerIOCCommands(shellCommands, server->getPARASIOC());
            iocShell.run();
        },
        "IOCShell",
        64u * 1024u);

    if(task == nullptr || !task->startDetached())
        PVA_LOG(LogLevel::ERROR,"Failed to start the IOC shell task");
    delete task;                     /* detached: the task does not use it */
}
#endif

#endif /* OSAL_OS_RTEMS */


#if OSAL_TARGET_OS == OSAL_OS_ZEPHYR

/*
 * ========================================================
 * ZEPHYR
 * ========================================================
 *
 * Zephyr starts the network stack (and, with CONFIG_NET_CONFIG_SETTINGS,
 * the static IPv4 set-up) before main(), then calls main(void) in the main
 * thread: Demo/PVAServerDemo/zephyr/src/zephyr_main.cpp, which calls
 * paras_pvaserver_main() below with argv. There is no file system: the
 * database and the DBD are embedded in the image (the build's PARAS_DB and
 * generated parasSupport.dbd) and loaded from memory.
 */
#include "OSALTask.h"
#include "OSALTime.h"
#include "OSALAtomic.h"
#if PARAS_SHELL
#include "../../Shell/Console/FreeRTOSConsole.h"   /* RtosConsole; hooks in zephyr_main.cpp */
#include "../../Shell/IOCShell.h"
#include "../../Shell/IOCCommands.h"
#endif

/* Embedded files (zephyr_main.cpp). */
extern "C" const char *paras_zephyr_database_text(void);
extern "C" const char *paras_zephyr_dbd_text(void);

/* Board hook: set the IOC clock before the IOC starts (see docs/TIMESTAMP.md),
 * e.g. with SNTP (sntp_simple()) or from an RTC, then setCurrentTime().
 * Without it, use the shell's timeSet. */
extern "C" __attribute__((weak)) void paras_time_init(void)
{
}

/**
 * @brief Set by the shell's `exit`; main() then stops the server and returns.
 */
static pva::osal::Atomic<bool> g_zephyrShutdownRequested(false);

#if PARAS_SHELL
/**
 * @brief Start the shell on its own task (Zephyr); the console polls the UART.
 */
static void startIOCShell(PVAServerDemo *server)
{
    /* RtosConsole polls the console UART (paras_console_read_char) and
     * sleeps between polls, so the shell task never holds the CPU. */
    pva::osal::ITask *task = pva::osal::createTask(
        [server]()
        {
            static paras::shell::RtosConsole shellConsole;
            static paras::shell::CommandRegistry shellCommands;
            static paras::shell::IOCShell iocShell(shellConsole, shellCommands);

            iocShell.registerBuiltins(PARAS_VERSION_TEXT);
            iocShell.setShutdownHandler(
                []() { g_zephyrShutdownRequested.store(true); });
            paras::shell::registerIOCCommands(shellCommands, server->getPARASIOC());
            iocShell.run();
        },
        "IOCShell",
        32u * 1024u);

    if(task == nullptr || !task->startDetached())
        PVA_LOG(LogLevel::ERROR,"Failed to start the IOC shell task");
    delete task;                     /* detached: the task does not use it */
}
#endif

/**
 * @brief Zephyr's main(void) is in zephyr_main.cpp; this is the PARAS entry.
 */
#define PARAS_DEMO_MAIN paras_pvaserver_main
extern "C" int paras_pvaserver_main(int argc, char **argv);

#endif /* OSAL_OS_ZEPHYR */

#ifndef PARAS_DEMO_MAIN
#define PARAS_DEMO_MAIN main
#endif

/**
 * @brief The common start-up (main, or the RTEMS/Zephyr entry calls it):
 *        database and DBD from the arguments or the defaults, then load and
 *        run.
 */
int PARAS_DEMO_MAIN(int argc, char **argv)
{
    const char *dbFile =
        (argc > 1) ? argv[1] : "Demo/db/paras_ioc_test.db";
    /* Default: the DBD generated for this build's component selection. */
    const char *dbdFile =
        (argc > 2) ? argv[2] : PARAS_DEFAULT_DBD;


    /*
      * Register PARAS Record Support and Device Support.
      */
    if(!PARAS_registerRecordDeviceDriver())
    {
        PVA_LOG(LogLevel::ERROR, "Failed to register record/device support");
        return EXIT_FAILURE;
    }

    /* The DBD must be loaded after the compiled implementations are published
     * and before any record is initialized. A relative path is resolved
     * against the current working directory, not the executable's location. */
#if OSAL_TARGET_OS == OSAL_OS_ZEPHYR
    if(!PARAS_loadDeviceSupportDBDText(paras_zephyr_dbd_text(), dbdFile))
#else
    if(!PARAS_loadDeviceSupportDBD(dbdFile))
#endif
    {
        PVA_LOG(LogLevel::ERROR,
                "Failed to load device-support DBD '%s'. The build generates "
                "it under build/<OS>/; run from the project root, or pass a "
                "DBD path as the second argument: %s <database.db> <file.dbd>",
                dbdFile, argv[0]);
        return EXIT_FAILURE;
    }

    /*
     * Keep the server alive for the entire application lifetime.
     */
    static PVAServerDemo server;


    /*
     * --------------------------------------------------------
     * Database loading
     *
     * This is common to Linux and FreeRTOS.
     * --------------------------------------------------------
     */
#if OSAL_TARGET_OS == OSAL_OS_ZEPHYR
    if(!server.loadDatabaseText(paras_zephyr_database_text(), dbFile))
#else
    if(!server.loadDatabase(dbFile))
#endif
    {
        PVA_LOG(
            LogLevel::ERROR,
            "Failed to load database");

        return EXIT_FAILURE;
    }

    PVA_LOG(
        LogLevel::INFO,
        "Database loaded");


#if OSAL_TARGET_OS == OSAL_OS_FREERTOS

    /*
     * ========================================================
     * FREERTOS
     * ========================================================
     */

    /*
     * Initialise FreeRTOS+TCP/libslirp.
     *
     * This must happen before starting the scheduler.
     */
    if(FreeRTOSNetworkInit() != 0)
    {
        PVA_LOG(
            LogLevel::ERROR,
            "FreeRTOS network initialization failed");

        return EXIT_FAILURE;
    }

    /*
     * Create PVA application task.
     */
    BaseType_t result =
        xTaskCreate(
            PVAApplicationTask,
            "PVAServer",
            configMINIMAL_STACK_SIZE * 4,
            &server,
            tskIDLE_PRIORITY + 1,
            nullptr);

    if(result != pdPASS)
    {
        PVA_LOG(
            LogLevel::ERROR,
            "Failed to create PVA server task");

        return EXIT_FAILURE;
    }

    PVA_LOG(
        LogLevel::INFO,
        "Starting FreeRTOS scheduler");

    /*
     * Start scheduler.
     *
     * Normally this does not return.
     */
    vTaskStartScheduler();

    /*
     * If execution reaches here, scheduler startup failed.
     */
    PVA_LOG(
        LogLevel::ERROR,
        "vTaskStartScheduler returned");

    return EXIT_FAILURE;

#elif OSAL_TARGET_OS == OSAL_OS_UCOS3

    {
        OS_ERR err;

        OSInit(&err);
        if(err != OS_ERR_NONE)
        {
            /* Plain printf: the kernel is not running yet, so the log lock
             * (a uC/OS-III mutex) cannot be used before OSStart(). */
            std::printf("OSInit failed (%d)\n", (int)err);
            return EXIT_FAILURE;
        }

        OSTaskCreate(&g_appTcb,
                     (CPU_CHAR *)"PARAS App",
                     UcosApplicationTask,
                     &server,
                     (OS_PRIO)PARAS_UCOS_APP_PRIO,
                     g_appStack,
                     PARAS_UCOS_APP_STACK_WORDS / 10u,
                     PARAS_UCOS_APP_STACK_WORDS,
                     0u, 0u, 0,
                     OS_OPT_TASK_STK_CHK | OS_OPT_TASK_STK_CLR,
                     &err);
        if(err != OS_ERR_NONE)
        {
            std::printf("Failed to create the PARAS application task (%d)\n", (int)err);
            return EXIT_FAILURE;
        }

        OSStart(&err);                /* does not return */
        std::printf("OSStart returned (%d)\n", (int)err);
        return EXIT_FAILURE;
    }

#elif OSAL_TARGET_OS == OSAL_OS_RTEMS

    paras_time_init();
    if(!pva::osal::timeAvailable())
    {
        PVA_LOG(LogLevel::WARN,"WARNING: IOC clock not set. Records keep timestamp 0 until the clock\n"
                    "         is set (paras_time_init(), setTimeProvider() or timeSet).");
    }

    if(!server.start(5075, 5076))
    {
        PVA_LOG(LogLevel::ERROR, "Failed to start PVA server");
        return EXIT_FAILURE;
    }

    PVA_LOG(LogLevel::INFO, "PVA Server started");

#if PARAS_SHELL
    startIOCShell(&server);
#endif

    server.run();

    /* Run until the shell's `exit`; without the shell, until reset. */
    while(!g_rtemsShutdownRequested.load())
        pva::osal::sleepMilliseconds(100u);

    PVA_LOG(LogLevel::INFO,"IOC shutdown requested; stopping scanner and PVA transport");
    server.stop();
    PVA_LOG(LogLevel::INFO,"IOC shutdown complete");
    return EXIT_SUCCESS;

#elif OSAL_TARGET_OS == OSAL_OS_ZEPHYR

    paras_time_init();
    if(!pva::osal::timeAvailable())
    {
        PVA_LOG(LogLevel::WARN,"WARNING: IOC clock not set. Records keep timestamp 0 until the clock\n"
                    "         is set (paras_time_init(), setTimeProvider() or timeSet).");
    }

    if(!server.start(5075, 5076))
    {
        PVA_LOG(LogLevel::ERROR, "Failed to start PVA server");
        return EXIT_FAILURE;
    }

    PVA_LOG(LogLevel::INFO, "PVA Server started on Zephyr (TCP %u)", (unsigned)server.tcpPort());

#if PARAS_SHELL
    startIOCShell(&server);
#endif

    server.run();

    /* Run until the shell's `exit`; without the shell, until reset. */
    while(!g_zephyrShutdownRequested.load())
        pva::osal::sleepMilliseconds(100u);

    PVA_LOG(LogLevel::INFO,"IOC shutdown requested; stopping scanner and PVA transport");
    server.stop();
    PVA_LOG(LogLevel::INFO,"IOC shutdown complete");
    return EXIT_SUCCESS;

#else

    /*
     * ========================================================
     * LINUX
     * ========================================================
     *
     * Linux does not need:
     *
     *   FreeRTOSNetworkInit()
     *   xTaskCreate()
     *   vTaskStartScheduler()
     *   FreeRTOSNetworkIsUp()
     *
     * The Linux OSAL socket implementation directly uses
     * the Linux/POSIX networking layer.
     */

    PVA_LOG(
        LogLevel::INFO,
        "Starting PVA server on Linux");

    /*
     * Start TCP and UDP PVA sockets, on EPICS_PVA_SERVER_PORT and
     * EPICS_PVA_BROADCAST_PORT when set (as CAPVAServerDemo and EPICS do),
     * else 5075 and 5076.
     */
    auto envPort = [](const char* name, unsigned fallback) -> uint16_t
    {
        const char* v = std::getenv(name);
        char* end = 0;
        const unsigned long n = (v != 0 && *v != '\0') ? std::strtoul(v, &end, 10) : 0;
        return static_cast<uint16_t>((n > 0 && n < 65536 && end != v && *end == '\0') ? n : fallback);
    };
    if(!server.start(envPort("EPICS_PVA_SERVER_PORT", 5075), envPort("EPICS_PVA_BROADCAST_PORT", 5076)))
    {
        PVA_LOG(
            LogLevel::ERROR,
            "Failed to start PVA server");

        return EXIT_FAILURE;
    }

    PVA_LOG(
        LogLevel::INFO,
        "PVA Server started");

    static std::atomic<bool> shutdownRequested(false);

#if PARAS_SHELL
    // Run the blocking stdin shell on its own thread so it never blocks
    // PVA network processing. Static lifetime keeps all referenced objects
    // alive for the application's lifetime. The shell's `exit` command
    // requests shutdown.
    static paras::shell::LinuxConsole shellConsole;
    static paras::shell::CommandRegistry shellCommands;
    static paras::shell::IOCShell iocShell(shellConsole, shellCommands);
    iocShell.registerBuiltins(PARAS_VERSION_TEXT);
    iocShell.setShutdownHandler([]() { shutdownRequested.store(true); });
    paras::shell::registerIOCCommands(shellCommands, server.getPARASIOC());
    std::thread shellThread([]()
    {
        ::pthread_setname_np(::pthread_self(), "PARASShell");
        iocShell.run();
    });
#else
    // Built without the IOC shell (PARAS_SHELL=n): SIGINT/SIGTERM request
    // shutdown instead. The handler only stores to a lock-free atomic.
    struct SignalHandler
    {
        static void onSignal(int) { shutdownRequested.store(true); }
    };
    std::signal(SIGINT, &SignalHandler::onSignal);
    std::signal(SIGTERM, &SignalHandler::onSignal);
    PVA_LOG(LogLevel::INFO, "IOC shell not built in; press Ctrl-C to stop");
#endif

    /*
     * Enter PVA server processing loop.
     */
    server.run();
    while(!shutdownRequested.load())
        std::this_thread::sleep_for(std::chrono::milliseconds(100));

    PVA_LOG(LogLevel::INFO, "IOC shutdown requested; stopping scanner and PVA transport");
    server.stop();
#if PARAS_SHELL
    if(shellThread.joinable()) shellThread.join();
#endif
    PVA_LOG(LogLevel::INFO, "IOC shutdown complete");
    return EXIT_SUCCESS;

#endif
}
