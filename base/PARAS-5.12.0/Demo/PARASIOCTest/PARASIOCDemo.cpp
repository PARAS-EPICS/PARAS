// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file PARASIOCDemo.cpp
 * @brief PARASIOCTest's IOC object: a smaller PVAServerDemo for testing record
 *        loading.
 *
 * It does not start the scanner, so periodic scans do not run; only PINI
 * records are processed, once, at start.
 */
#include "PARASIOCDemo.h"

#include "DBParser.h"
#include "PARASRecordInstance.h"
#include "PVALog.h"

#include <cstdio>
#include <vector>

/** @brief Database, IOC core and PVA server, not started. */
PARASIOCDemo::PARASIOCDemo()
    : database(),
	  ioc(database),
      server(database,ioc),
      running(false)
{
}

/** @brief Stops the server. */
PARASIOCDemo::~PARASIOCDemo()
{
    stop();
}

/** @brief Load the records of .db file `filename`. */
bool PARASIOCDemo::loadDatabase(const char *filename)
{
    return createRecordsFromDatabase(filename);
}

/** @brief Parse the .db and create the records in the EPICS iocInit order. */
bool PARASIOCDemo::createRecordsFromDatabase(
    const char* filename)
{
    DBParser parser;

    std::vector<DBRecordDef> records;

    if(!parser.parseFile(filename, records))
    {
        PVA_LOG(
            LogLevel::ERROR,
            "Failed to parse database: %s",
            filename);

        return false;
    }

    /* EPICS iocInit order: support init, pass 0 for every record, forward
     * links, pass 1 for every record, then add and schedule. PARASIOC owns
     * the instances it creates. */
    if(!ioc.loadRecords(records))
    {
        PVA_LOG(LogLevel::ERROR,
                "Failed to load records from %s",
                filename);
        return false;
    }

    PVA_LOG(
        LogLevel::INFO,
        "PARAS IOC database loaded: %zu records",
        records.size());

    return true;
}


/**
 * @brief Open the PVA UDP and TCP sockets; without the scanner, PINI records
 *        are processed here.
 */
bool PARASIOCDemo::start(uint16_t tcpPort, uint16_t udpPort)
{
    if(!server.open(udpPort))
    {
        PVA_LOG(LogLevel::ERROR,
                "Failed to open PVA UDP discovery socket on port %u",
                (unsigned)udpPort);
        return false;
    }

    if(!server.openTCP(tcpPort))
    {
        PVA_LOG(LogLevel::ERROR,
                "Failed to open PVA TCP socket on port %u",
                (unsigned)tcpPort);
        server.close();
        return false;
    }

    running = true;

    /* This demo does not run the scanner; process PINI records here. */
    ioc.processAtInit();

    PVA_LOG(LogLevel::INFO,
            "PVA Server started: UDP=%u TCP=%u",
            (unsigned)udpPort, (unsigned)tcpPort);

    return true;
}

/** @brief Serve clients until stop(). */
void PARASIOCDemo::run()
{
    if(!running)
        return;

    server.run();
}

/** @brief Close the server. */
void PARASIOCDemo::stop()
{
    if(!running)
        return;

    server.close();
    running = false;
}
