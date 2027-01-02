// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file paras_start.cpp
 * @brief PARAS - start-up for the FreeRTOS ZynqMP image (C++: see
 *        paras_app_main)
 *
 * The PARAS demo mains (Demo/\<demo>/main.cpp) are compiled with
 * -Dmain=paras_app_main by the PARAS Makefile (FREERTOS_PORT=ZYNQMP), the
 * same idea as rtems_init.c on RTEMS: this file owns the real main(), sets
 * up the console and passes the database and DBD paths, which live in the
 * read-only file system linked into the image (port/paras_romfs.c).
 *
 * It also provides paras_time_init() (IOC clock from the ZynqMP RTC, below)
 * sets the environment from /paras/env (ZYNQMP_ROOTFS_ENV: NAME=VALUE lines)
 * and points Secure PVA at the TLS identity in the image (ZYNQMP_ROOTFS_ID:
 * /paras/id/ or /paras/id.pem) unless EPICS_PVAS_TLS_KEYCHAIN is set.
 *
 * paras_app_main() then does exactly what it does on the POSIX simulator:
 * register record/device support, load DBD and database, FreeRTOSNetworkInit(),
 * create the server task and start the scheduler.
 *
 * Built with PARAS_START_APP_IOC (lib/\<target>/libparas-start.a, for the IOC
 * of an application TOP): the App's main() (paras::iocMain) is compiled as
 * paras_app_main and expects the scheduler and the network to be running.
 * So main() here starts the network, creates the task "PARASIOC" and starts
 * the scheduler; that task waits for the network, sets the clock and runs
 * paras_app_main("ioc", "/paras/st.cmd") with TOP=/paras: the App's
 * start-up script and db/, dbd/ from the image (configure/RULES_APP).
 */
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>

/* newlib declares setenv() only for POSIX builds, not with -std=c++11
 * (strict ANSI); the function is in its libc either way. */
extern "C" int setenv( const char * name, const char * value, int overwrite );
#include "OSALTime.h"   /* PARAS: this file is compiled by the PARAS Makefile */

extern "C" {
#include "FreeRTOS.h"
#include "task.h"
#include "xil_io.h"
void paras_console_init( void );
void paras_fault_init( void );
}

/*
 * IOC clock from the ZynqMP real-time clock (RTC, low-power domain).
 *
 * The PARAS demo mains call paras_time_init() once the network is up,
 * before the IOC starts; their default is an empty weak function. This
 * strong one reads the RTC's CURRENT_TIME register (seconds since 1970)
 * and calibrates the PARAS FreeRTOS clock from it.
 *
 *   QEMU xlnx-zcu102: the RTC model starts at the host's current time.
 *   BZ10V2:           valid when the RTC has a battery and was set once
 *                     (e.g. from Linux/U-Boot); otherwise it reads a small
 *                     number and the clock stays unset, as before.
 *
 * Build with -DPARAS_ZYNQMP_NO_RTC to skip it (e.g. to use SNTP or a
 * timing-system provider instead, registered with setTimeProvider()).
 */
#ifndef PARAS_ZYNQMP_RTC_CURRENT_TIME
#define PARAS_ZYNQMP_RTC_CURRENT_TIME    0xFFA60010U
#endif
#define PARAS_RTC_MIN_VALID_SECONDS      1577836800U   /* 2020-01-01 */

#ifndef PARAS_ZYNQMP_NO_RTC
/**
 * @brief Set the IOC clock from the ZynqMP real-time clock at start-up, if the
 *        RTC has been set.
 */
extern "C" void paras_time_init( void )
{
    const uint32_t seconds = Xil_In32( PARAS_ZYNQMP_RTC_CURRENT_TIME );

    if( seconds < PARAS_RTC_MIN_VALID_SECONDS )
    {
        std::printf( "PARAS: RTC not set (reads %lu) - IOC clock left unset\r\n",
                     ( unsigned long ) seconds );
        return;
    }

    if( pva::osal::setCurrentTime( pva::osal::TimeStamp( ( int64_t ) seconds, 0 ) ) )
    {
        std::printf( "PARAS: IOC clock set from RTC: %lu s past epoch\r\n",
                     ( unsigned long ) seconds );
    }
}
#endif

#ifndef PARAS_ROOTFS_DB
#define PARAS_ROOTFS_DB     "/paras/ioc.db"
#endif
#ifndef PARAS_ROOTFS_DBD
#define PARAS_ROOTFS_DBD    "/paras/parasSupport.dbd"
#endif

/**
 * @brief The renamed demo main().
 *
 * C++ linkage: -Dmain=... drops main's implicit C linkage, so this declaration
 * must stay in a C++ file.
 */
int paras_app_main( int argc, char ** argv );

/**
 * @brief Environment from the image (Makefile ZYNQMP_ROOTFS_ENV): NAME=VALUE
 *        per line; blank lines and lines starting with # are skipped.
 */
static void paras_image_env( void )
{
    std::FILE * f = std::fopen( "/paras/env", "r" );
    if( f == nullptr )
    {
        return;
    }
    char line[ 256 ];
    while( std::fgets( line, sizeof( line ), f ) != nullptr )
    {
        char * p = line;
        while( *p == ' ' || *p == '\t' )
        {
            ++p;
        }
        char * end = p + std::strlen( p );
        while( end > p && ( end[ -1 ] == '\n' || end[ -1 ] == '\r' || end[ -1 ] == ' ' ) )
        {
            *--end = '\0';
        }
        char * eq = std::strchr( p, '=' );
        if( *p == '\0' || *p == '#' || eq == nullptr || eq == p )
        {
            continue;
        }
        *eq = '\0';
        setenv( p, eq + 1, 1 );
        std::printf( "env %s=%s\r\n", p, eq + 1 );
    }
    std::fclose( f );
}

/** @brief TLS identity linked into the image (Makefile ZYNQMP_ROOTFS_ID). */
static void paras_tls_identity( void )
{
    if( std::getenv( "EPICS_PVAS_TLS_KEYCHAIN" ) != nullptr )
    {
        return;
    }
    static const char * const candidates[][ 2 ] =
    {
        { "/paras/id/key.pem", "/paras/id"     },
        { "/paras/id.pem",     "/paras/id.pem" },
    };
    for( const auto & c : candidates )
    {
        if( std::FILE * f = std::fopen( c[ 0 ], "r" ) )
        {
            std::fclose( f );
            setenv( "EPICS_PVAS_TLS_KEYCHAIN", c[ 1 ], 1 );
            std::printf( "TLS identity %s (EPICS_PVAS_TLS_KEYCHAIN)\r\n", c[ 1 ] );
            return;
        }
    }
}

#ifdef PARAS_START_APP_IOC

extern "C" int FreeRTOSNetworkInit( void );
extern "C" int FreeRTOSNetworkIsUp( void );
#ifdef PARAS_ZYNQMP_NO_RTC
/** @brief Builds without the RTC: the IOC clock is left unset. */
extern "C" void paras_time_init( void )
{
}
#endif

/* Stack of the task that runs the App's start-up script and IOC (words). */
#ifndef PARAS_IOC_TASK_STACK_WORDS
#ifdef PVA_OSAL_FREERTOS_TASK_STACK
#define PARAS_IOC_TASK_STACK_WORDS    ( 2 * ( PVA_OSAL_FREERTOS_TASK_STACK ) )
#else
#define PARAS_IOC_TASK_STACK_WORDS    16384u
#endif
#endif

/**
 * @brief The IOC task: wait for the network, set the clock, then run the
 *        startup script /paras/st.cmd like an EPICS IOC's st.cmd.
 */
static void paras_ioc_task( void * )
{
    static char a0[] = "ioc";
    static char a1[] = "/paras/st.cmd";
    static char * argv[] = { a0, a1, nullptr };

    while( !FreeRTOSNetworkIsUp() )
    {
        vTaskDelay( pdMS_TO_TICKS( 100 ) );
    }
    paras_time_init();
    const int rc = paras_app_main( 2, argv );   /* runs the IOC; normally does not return */
    std::printf( "PARAS: IOC ended (%d)\r\n", rc );
    vTaskDelete( nullptr );
}

/**
 * @brief Board entry (application image): console and fault reporting,
 *        TOP=/paras, the image's environment and TLS identity, the network,
 *        then the IOC task and the scheduler.
 */
int main( void )
{
    paras_console_init();
    paras_fault_init();
    std::printf( "\r\n=== PARAS on FreeRTOS %s / ZynqMP Cortex-A53 ===\r\n", tskKERNEL_VERSION_NUMBER );
    std::printf( "start-up script /paras/st.cmd (TOP=/paras)\r\n" );
    setenv( "TOP", "/paras", 0 );
    paras_image_env();
    paras_tls_identity();
    if( FreeRTOSNetworkInit() != 0 )
    {
        std::printf( "PARAS: network initialization failed\r\n" );
        for( ; ; )
        {
        }
    }
    if( xTaskCreate( paras_ioc_task, "PARASIOC", PARAS_IOC_TASK_STACK_WORDS, nullptr,
                     tskIDLE_PRIORITY + 1, nullptr ) != pdPASS )
    {
        std::printf( "PARAS: cannot create the IOC task\r\n" );
        for( ; ; )
        {
        }
    }
    vTaskStartScheduler();
    std::printf( "PARAS: vTaskStartScheduler returned\r\n" );
    for( ; ; )
    {
    }
}

#else /* the core's demo images */

/**
 * @brief Board entry (the core's demo images): load the built-in database and
 *        DBD named at build time (PARAS_ROOTFS_DB, PARAS_ROOTFS_DBD) and run
 *        the IOC.
 */
int main( void )
{
    static char a0[] = "paras";
    static char a1[] = PARAS_ROOTFS_DB;
    static char a2[] = PARAS_ROOTFS_DBD;
    static char * argv[] = { a0, a1, a2, nullptr };
    int rc;

    paras_console_init();
    paras_fault_init();          /* faults print ESR/ELR/FAR instead of a silent halt */
    std::printf( "\r\n=== PARAS on FreeRTOS %s / ZynqMP Cortex-A53 ===\r\n", tskKERNEL_VERSION_NUMBER );
    std::printf( "database %s, DBD %s\r\n", argv[ 1 ], argv[ 2 ] );
    paras_image_env();
    paras_tls_identity();

    rc = paras_app_main( 3, argv );   /* normally does not return */

    std::printf( "PARAS: main returned %d (start-up failed - see messages above)\r\n", rc );

    for( ; ; )
    {
    }
}

#endif /* PARAS_START_APP_IOC */
