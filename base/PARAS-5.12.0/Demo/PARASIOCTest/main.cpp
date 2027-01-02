// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file main.cpp
 * @brief PARASIOCTest: load a database into the IOC and serve it over PVA,
 *        without the scanner (see PARASIOCDemo.cpp).
 *
 *   PARASIOCTest [database.db] [support.dbd]    (make OS=LINUX parasioc)
 */
#include "paras_config.h"
#include "PARASIOCDemo.h"
#include "PARASRegisterRecordDeviceDriver.h"
#include "DeviceSupportDBD.h"
#include "PVALog.h"

#include <cstdlib>
#include <cstdio>

#if OSAL_TARGET_OS == OSAL_OS_FREERTOS

extern "C" {
#include "FreeRTOS.h"
#include "task.h"
}

#include "FreeRTOSNetworkSupport.h"


/**
 * @brief FreeRTOS: wait for the network, then load the database and run the
 *        server.
 */
static void PARASApplicationTask(void *pvParameter)
{
    PARASIOCDemo *demo =
        static_cast<PARASIOCDemo *>(pvParameter);

    if(demo == nullptr)
    {
        vTaskDelete(nullptr);
        return;
    }

    PVA_LOG(
        LogLevel::INFO,
        "PARAS task waiting for FreeRTOS network...");

    while(!FreeRTOSNetworkIsUp())
    {
        vTaskDelay(pdMS_TO_TICKS(100));
    }

    PVA_LOG(
        LogLevel::INFO,
        "FreeRTOS network is UP");

    if(!demo->start(5075, 5076))
    {
        PVA_LOG(
            LogLevel::ERROR,
            "Failed to start PARAS PVA server");

        vTaskDelete(nullptr);
        return;
    }

    PVA_LOG(
        LogLevel::INFO,
        "PARAS PVA Server started");

    demo->run();

    vTaskDelete(nullptr);
}

#endif


int main(int argc, char **argv)
{
    const char *dbFile =
        (argc > 1) ? argv[1] : "Demo/db/paras_ioc_test.db";
    /* Default: the DBD generated for this build's component selection. */
    const char *dbdFile =
        (argc > 2) ? argv[2] : PARAS_DEFAULT_DBD;

    PVA_LOG(LogLevel::INFO,
        "========================================\n"
        " PARAS IOC + PVA TEST\n"
        "========================================");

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
    if(!PARAS_loadDeviceSupportDBD(dbdFile))
    {
        PVA_LOG(LogLevel::ERROR,
                "Failed to load device-support DBD '%s'. The build generates "
                "it under build/<OS>/; run from the project root, or pass a "
                "DBD path as the second argument: %s <database.db> <file.dbd>",
                dbdFile, argv[0]);
        return EXIT_FAILURE;
    }

    /*
     * PARASIOCDemo owns:
     *
     *   PVDatabase
     *   PARASIOC
     *   PVAUDP
     *
     * PARASIOC and PVA operate on the same database.
     */
    static PARASIOCDemo demo;

    /*
     * Load the database through PARAS IOC.
     */
    if(!demo.loadDatabase(dbFile))
    {
        PVA_LOG(
            LogLevel::ERROR,
            "Failed to load PARAS IOC database");

        return EXIT_FAILURE;
    }

    PVA_LOG(
        LogLevel::INFO,
        "PARAS IOC database loaded");

#if OSAL_TARGET_OS == OSAL_OS_FREERTOS

    /*
     * Initialise FreeRTOS+TCP/libslirp.
     */
    if(FreeRTOSNetworkInit() != 0)
    {
        PVA_LOG(
            LogLevel::ERROR,
            "FreeRTOS network initialization failed");

        return EXIT_FAILURE;
    }

    /*
     * Create the PARAS application task.
     */
    BaseType_t result =
        xTaskCreate(
            PARASApplicationTask,
            "PARAS",
            configMINIMAL_STACK_SIZE * 4,
            &demo,
            tskIDLE_PRIORITY + 1,
            nullptr);

    if(result != pdPASS)
    {
        PVA_LOG(
            LogLevel::ERROR,
            "Failed to create PARAS task");

        return EXIT_FAILURE;
    }

    PVA_LOG(
        LogLevel::INFO,
        "Starting FreeRTOS scheduler");

    vTaskStartScheduler();

    /*
     * Normally scheduler does not return.
     */
    PVA_LOG(
        LogLevel::ERROR,
        "vTaskStartScheduler returned");

    return EXIT_FAILURE;

#else

    /*
     * Linux.
     */
    PVA_LOG(
        LogLevel::INFO,
        "Starting PARAS PVA server on Linux");

    if(!demo.start(5075, 5076))
    {
        PVA_LOG(
            LogLevel::ERROR,
            "Failed to start PARAS PVA server");

        return EXIT_FAILURE;
    }

    PVA_LOG(
        LogLevel::INFO,
        "PARAS PVA Server started");

    demo.run();
  for(;;);
    return EXIT_SUCCESS;

#endif
}
