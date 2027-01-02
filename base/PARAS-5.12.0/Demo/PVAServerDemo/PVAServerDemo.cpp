// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file PVAServerDemo.cpp
 * @brief The demo IOC object: parses a .db (from a file, or from text on
 *        targets without a file system), loads the records into the IOC in the
 *        EPICS iocInit order, starts the PVA TCP and UDP servers and runs them
 *        until stop().
 */
#include "PVAServerDemo.h"

#include "DBParser.h"
#include "PVRecordFactory.h"
#include "PVALog.h"
#include "PARASRecordInstance.h"
#include "PVAConnection.h"
#include "PVARpc.h"
#include <cstdlib>

namespace
{
/**
 * @brief Example RPC service, so that `pvcall PARAS:DEMO:ADD a=1 b=2` works out
 *        of the box.
 *
 * Applications register their own services the same way, before the PVA server
 * starts.
 */
class DemoAddService : public IRpcService
{
public:
    /** @brief PARAS:DEMO:ADD: the sum of the arguments a and b. */
    bool call(const PVValue& args, TypeDef& type, PVValue& result, std::string& error) override
    {
        std::string a, b;
        if(!rpcArgument(args, "a", a) || !rpcArgument(args, "b", b))
        {
            error = "usage: pvcall PARAS:DEMO:ADD a=<number> b=<number>";
            return false;
        }
        char* endA = 0;
        char* endB = 0;
        const double x = std::strtod(a.c_str(), &endA);
        const double y = std::strtod(b.c_str(), &endB);
        if(endA == a.c_str() || *endA != '\0' || endB == b.c_str() || *endB != '\0')
        {
            error = "a and b must be numbers";
            return false;
        }
        rpcResultDouble(x + y, type, result);
        return true;
    }
};
}

#include <cstdio>
#include <iostream>
#include <vector>

/**
 * @brief The demo IOC: database, IOC and PVA server, and PVA monitors fed from
 *        the IOC's monitor events (EPICS semantics: MDEL/ADEL deadbands, alarm
 *        changes).
 */
PVAServerDemo::PVAServerDemo()
    : database(),
	  parasIOC(database),
	  fanout(),
	  server(database, parasIOC),
      running(false)
{
    // PVA monitors get the IOC's monitor events with EPICS semantics: every
    // processing (scan, forward link, put from any protocol) raises events
    // past MDEL/ADEL or on an alarm change, and PVA forwards the ones QSRV
    // sends by default (DBE_VALUE | DBE_ALARM). publishMonitorUpdate() only
    // queues, so the scanner is never held up by a slow client. Puts are
    // reported here too, so the connections do not publish their own.
    fanout.addListener(
        [](const std::string& name,
           const TypeDef& type,
           const PVValue& value,
           uint64_t sequence,
           uint16_t eventMask)
        {
            if(eventMask & (paras::DBE_VALUE | paras::DBE_ALARM))
                PVAConnection::publishMonitorUpdate(name, type, value, sequence);
        });
    fanout.attach(parasIOC);
    PVAConnection::setPublishOwnPuts(false);

    static DemoAddService demoAdd;
    RpcServiceRegistry::registerService("PARAS:DEMO:ADD", &demoAdd);
}

/** @brief Stops the servers. */
PVAServerDemo::~PVAServerDemo()
{
    stop();
}

/** @brief Load the records of .db file `filename`. */
bool PVAServerDemo::loadDatabase(const char *filename)
{
    return createRecordsFromDatabase(filename);
}

/**
 * @brief Same, from database text in memory (an image without a file system,
 *        e.g. Zephyr, embeds it).
 *
 * `name` is only used in messages.
 */
bool PVAServerDemo::loadDatabaseText(const char *text, const char *name)
{
    DBParser parser;
    std::vector<DBRecordDef> records;

    if(text == nullptr || !parser.parseText(text, records))
    {
        PVA_LOG(LogLevel::ERROR,
                "Failed to parse database: %s",
                name);
        return false;
    }
    return loadRecords(records, name);
}


/**
 * @brief Parse the database and hand every record definition to PARASIOC, which
 *        initializes them in EPICS order and owns the resulting instances.
 */
bool PVAServerDemo::createRecordsFromDatabase(
    const char* filename)
{
    DBParser parser;
    std::vector<DBRecordDef> records;

    if(!parser.parseFile(filename, records))
    {
        PVA_LOG(LogLevel::ERROR,
                "Failed to parse database: %s",
                filename);
        return false;
    }
    return loadRecords(records, filename);
}

/**
 * @brief Create the records in the EPICS iocInit order: support init, pass 0
 *        for every record, forward links, pass 1, then add them and schedule
 *        scans.
 */
bool PVAServerDemo::loadRecords(const std::vector<DBRecordDef>& records,
                                const char* filename)
{
    /* EPICS iocInit order: support init, pass 0 for every record, forward
     * links, pass 1 for every record, then add and schedule. PARASIOC owns
     * the instances it creates. */
    if(!parasIOC.loadRecords(records))
    {
        PVA_LOG(LogLevel::ERROR,
                "Failed to load records from %s",
                filename);
        return false;
    }

    PVA_LOG(LogLevel::INFO,
            "PARAS IOC database loaded: %zu records",
            records.size());

    return true;
}


/**
 * @brief Start in dependency order: discovery socket, TCP listener, then
 *        scanner.
 *
 * If any stage fails, unwind the resources that were already opened.
 */
bool PVAServerDemo::start(uint16_t tcpPort, uint16_t udpPort)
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

    if(!parasIOC.startScanner())
    {
        PVA_LOG(LogLevel::ERROR, "Failed to start PARAS scanner");
        server.close();
        return false;
    }

    running = true;

    PVA_LOG(LogLevel::INFO,
            "PVA Server started: UDP=%u TCP=%u",
            (unsigned)udpPort, (unsigned)server.tcpPort());

    return true;
}

/** @brief Serve clients until stop(). */
void PVAServerDemo::run()
{
    if(!running)
        return;

    server.run();
}

/**
 * @brief Stop producers before transport teardown: scanner callbacks may
 *        publish monitor events, so they must be quiescent before connections
 *        are closed.
 */
void PVAServerDemo::stop()
{
    /* Stop record callbacks before closing transport or destroying IOC state. */
    parasIOC.stopScanner();

    if(!running)
        return;

    server.close();
    running = false;
}
