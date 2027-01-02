/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file FreeRTOSNetworkSupport.c
 * @brief FreeRTOS POSIX/Linux simulator support for the PVA server.
 *
 * This file contains the application hooks required by FreeRTOS kernel and
 * FreeRTOS+TCP.  It intentionally does NOT contain the TCP echo application.
 */

#include <stdio.h>
#include <stdarg.h>
#include <stdint.h>
#include <time.h>
#include <unistd.h>
#include <strings.h>
#include <stdlib.h>

#include "FreeRTOS.h"
#include "task.h"
#include "FreeRTOS_IP.h"
#include "FreeRTOS_Sockets.h"
#include "FreeRTOSNetworkSupport.h"





/* --------------------------------------------------------------------------
 * FreeRTOS+TCP / libslirp network initialization
 * -------------------------------------------------------------------------- */

/**
 * @brief The POSIX FreeRTOS demo uses one physical interface and several
 *        possible endpoints.
 *
 * We only need endpoint 0 for the PVA application.
 */
static NetworkInterface_t xInterfaces[1];
static NetworkEndPoint_t xEndPoints[4];

/**
 * @brief Static network configuration.
 *
 * These values come from FreeRTOSConfig.h, exactly as used by the
 * FreeRTOS POSIX/libslirp demo.
 */
static const uint8_t ucIPAddress[4] =
{
    configIP_ADDR0,
    configIP_ADDR1,
    configIP_ADDR2,
    configIP_ADDR3
};

static const uint8_t ucNetMask[4] =
{
    configNET_MASK0,
    configNET_MASK1,
    configNET_MASK2,
    configNET_MASK3
};

static const uint8_t ucGatewayAddress[4] =
{
    configGATEWAY_ADDR0,
    configGATEWAY_ADDR1,
    configGATEWAY_ADDR2,
    configGATEWAY_ADDR3
};

static const uint8_t ucDNSServerAddress[4] =
{
    configDNS_SERVER_ADDR0,
    configDNS_SERVER_ADDR1,
    configDNS_SERVER_ADDR2,
    configDNS_SERVER_ADDR3
};

static const uint8_t ucMACAddress[6] =
{
    configMAC_ADDR0,
    configMAC_ADDR1,
    configMAC_ADDR2,
    configMAC_ADDR3,
    configMAC_ADDR4,
    configMAC_ADDR5
};

/** @brief Set when FreeRTOS+TCP reports eNetworkUp. */
static volatile int xPVA_NetworkUp = 0;


/**
 * @brief Start FreeRTOS+TCP on the simulator's libslirp interface (user-mode
 *        NAT, no host configuration needed).
 *
 * The network is up when the IP event hook below reports it.
 */
int FreeRTOSNetworkInit(void)
{
    BaseType_t xResult;

    /*
     * This function is supplied by the FreeRTOS+TCP libslirp
     * network interface.
     */
    extern NetworkInterface_t *
    pxLibslirp_FillInterfaceDescriptor(
        BaseType_t xEMACIndex,
        NetworkInterface_t * pxInterface);

    FreeRTOS_debug_printf(
        ( "PVA: Initialising FreeRTOS+TCP/libslirp\r\n" ));

    /*
     * Connect FreeRTOS+TCP to the libslirp virtual network interface.
     */
    if( pxLibslirp_FillInterfaceDescriptor(
            0,
            &( xInterfaces[0] ) ) == NULL )
    {
        FreeRTOS_debug_printf(
            ( "PVA: pxLibslirp_FillInterfaceDescriptor failed\r\n" ));

        return -1;
    }

    /*
     * Configure endpoint 0.
     */
    FreeRTOS_FillEndPoint(
        &( xInterfaces[0] ),
        &( xEndPoints[0] ),
        ucIPAddress,
        ucNetMask,
        ucGatewayAddress,
        ucDNSServerAddress,
        ucMACAddress );

#if ( ipconfigUSE_DHCP != 0 )

    /*
     * PVA currently uses static IP configuration, but retain the same
     * structure as the standard FreeRTOS POSIX demo.
     */
    xEndPoints[0].bits.bWantDHCP = pdTRUE;

#endif

    /*
     * Initialise FreeRTOS+TCP.
     */
    xResult = FreeRTOS_IPInit_Multi();

    if( xResult != pdTRUE )
    {
        FreeRTOS_debug_printf(
            ( "PVA: FreeRTOS_IPInit_Multi failed\r\n" ));

        return -1;
    }

    FreeRTOS_debug_printf(
        ( "PVA: FreeRTOS+TCP initialised\r\n" ));

    return 0;
}


/** @brief True (non-zero) once FreeRTOS+TCP reported the network up. */
int FreeRTOSNetworkIsUp(void)
{
    return xPVA_NetworkUp;
}

/* --------------------------------------------------------------------------
 * FreeRTOS application hooks
 * -------------------------------------------------------------------------- */



/**
 * @brief FreeRTOS+TCP calls this when the network goes up (the address is
 *        known) or down; FreeRTOSNetworkIsUp() reports it.
 */
void vApplicationIPNetworkEventHook_Multi(
    eIPCallbackEvent_t eNetworkEvent,
    struct xNetworkEndPoint * pxEndPoint )
{
    uint32_t ulIPAddress;
    uint32_t ulNetMask;
    uint32_t ulGatewayAddress;
    uint32_t ulDNSServerAddress;
    char cBuffer[16];

    if( eNetworkEvent == eNetworkUp )
    {
        FreeRTOS_GetEndPointConfiguration(
            &ulIPAddress,
            &ulNetMask,
            &ulGatewayAddress,
            &ulDNSServerAddress,
            pxEndPoint );

        FreeRTOS_inet_ntoa(
            ulIPAddress,
            cBuffer );

        FreeRTOS_debug_printf(
            ( "FreeRTOS network UP: IP Address: %s\r\n",
              cBuffer ) );

        xPVA_NetworkUp = 1;
    }
    else
    {
        xPVA_NetworkUp = 0;

        FreeRTOS_debug_printf(
            ( "FreeRTOS network DOWN\r\n" ) );
    }
}
/**
 * @brief FreeRTOS hook: pvPortMalloc() failed.
 *
 * Treated as an assertion failure.
 */
void vApplicationMallocFailedHook( void )
{
    vAssertCalled( __FILE__, __LINE__ );
}


/**
 * @brief The FreeRTOS POSIX port uses the idle hook.
 *
 * Keep the same small delay used by the standard POSIX demo.
 */
void vApplicationIdleHook( void )
{
    usleep( 15000 );
}


/**
 * @brief Stack overflow checking is not really functional in the POSIX
 *        simulator, but FreeRTOS still requires the hook when enabled.
 */
void vApplicationStackOverflowHook( TaskHandle_t pxTask,
                                    char * pcTaskName )
{
    ( void ) pxTask;
    ( void ) pcTaskName;

    vAssertCalled( __FILE__, __LINE__ );
}


/** @brief FreeRTOS tick hook: nothing to do. */
void vApplicationTickHook( void )
{
    /* Nothing required for the PVA application. */
}


/** @brief Called once when the FreeRTOS timer/daemon task starts. */
void vApplicationDaemonTaskStartupHook( void )
{
    /* Nothing required for the PVA application. */
}


/* --------------------------------------------------------------------------
 * FreeRTOS logging
 * -------------------------------------------------------------------------- */

/** @brief FreeRTOS+TCP log output: printf-style to stdout. */
void vLoggingPrintf( const char * pcFormat,
                     ... )
{
    va_list args;

    va_start( args, pcFormat );
    vprintf( pcFormat, args );
    va_end( args );
}


/* --------------------------------------------------------------------------
 * FreeRTOS assert
 * -------------------------------------------------------------------------- */

/**
 * @brief FreeRTOS assertion failed: print the file and line and abort, so the
 *        simulator stops at the fault.
 */
void vAssertCalled( const char * const pcFileName,
                    unsigned long ulLine )
{
    fprintf( stderr,
             "vAssertCalled( %s %lu )\n",
             pcFileName,
             ulLine );

    /*
     * Do not enter the infinite debugger loop used by the original
     * FreeRTOS POSIX demo.
     *
     * For the PVA application, aborting is more useful because an
     * assertion failure should immediately identify the problem.
     */
    fflush( stderr );

    abort();
}


/* --------------------------------------------------------------------------
 * Random number support
 *
 * This follows the pseudo-random implementation used by the standard
 * FreeRTOS POSIX networking demo.
 * -------------------------------------------------------------------------- */

static UBaseType_t ulNextRand;


/** @brief Same algorithm used by the FreeRTOS POSIX demo. */
static UBaseType_t uxRand( void )
{
    const uint32_t ulMultiplier = 0x015a4e35UL;
    const uint32_t ulIncrement  = 1UL;

    ulNextRand = ( ulMultiplier * ulNextRand ) + ulIncrement;

    return ( UBaseType_t )
           ( ( ulNextRand >> 16UL ) & 0x7fffUL );
}


/** @brief Seed the pseudo-random generator. */
static void prvSeedRandom( void )
{
    time_t xTimeNow;

    time( &xTimeNow );

    ulNextRand = ( UBaseType_t ) xTimeNow;
}


/* --------------------------------------------------------------------------
 * FreeRTOS+TCP random number callback
 * -------------------------------------------------------------------------- */

/**
 * @brief FreeRTOS+TCP: a random number (simulator generator, seeded on first
 *        use).
 *
 * @return pdFALSE for a null pointer
 */
BaseType_t xApplicationGetRandomNumber( uint32_t * pulNumber )
{
    if( pulNumber == NULL )
    {
        return pdFALSE;
    }

    /*
     * Make sure the generator has a non-zero seed.
     */
    if( ulNextRand == 0 )
    {
        prvSeedRandom();
    }

    *pulNumber = ( uint32_t ) uxRand();

    return pdTRUE;
}


/* --------------------------------------------------------------------------
 * TCP Initial Sequence Number callback
 *
 * This is the same dummy/pseudo-random implementation used by the
 * FreeRTOS POSIX demo.
 * -------------------------------------------------------------------------- */

/**
 * @brief FreeRTOS+TCP: the initial sequence number of a new TCP connection (a
 *        random number here; the addresses and ports are not used).
 */
uint32_t ulApplicationGetNextSequenceNumber(
    uint32_t ulSourceAddress,
    uint16_t usSourcePort,
    uint32_t ulDestinationAddress,
    uint16_t usDestinationPort )
{
    ( void ) ulSourceAddress;
    ( void ) usSourcePort;
    ( void ) ulDestinationAddress;
    ( void ) usDestinationPort;

    if( ulNextRand == 0 )
    {
        prvSeedRandom();
    }

    return ( uint32_t ) uxRand();
}


/* --------------------------------------------------------------------------
 * Optional DNS / hostname hooks
 *
 * These are only required when LLMNR/NBNS is enabled.
 * -------------------------------------------------------------------------- */

#if ( ipconfigUSE_LLMNR != 0 ) || \
    ( ipconfigUSE_NBNS != 0 ) || \
    ( ipconfigDHCP_REGISTER_HOSTNAME == 1 )

/** @brief FreeRTOS+TCP: this host's name, "PVA". */
const char * pcApplicationHostnameHook( void )
{
    return "PVA";
}

#endif


#if ( ipconfigUSE_LLMNR != 0 ) || ( ipconfigUSE_NBNS != 0 )

#if defined( ipconfigIPv4_BACKWARD_COMPATIBLE ) && \
    ( ipconfigIPv4_BACKWARD_COMPATIBLE == 0 )

/** @brief LLMNR/NBNS name queries: answer only for the name "PVA". */
BaseType_t xApplicationDNSQueryHook_Multi(
    struct xNetworkEndPoint * pxEndPoint,
    const char * pcName )
{
    ( void ) pxEndPoint;

    if( pcName == NULL )
    {
        return pdFAIL;
    }

    if( strcasecmp( pcName, "PVA" ) == 0 )
    {
        return pdPASS;
    }

    return pdFAIL;
}

#else

/** @brief FreeRTOS+TCP: answer name queries (LLMNR/NBNS) for "PVA" only. */
BaseType_t xApplicationDNSQueryHook( const char * pcName )
{
    if( pcName == NULL )
    {
        return pdFAIL;
    }

    if( strcasecmp( pcName, "PVA" ) == 0 )
    {
        return pdPASS;
    }

    return pdFAIL;
}

#endif

#endif
