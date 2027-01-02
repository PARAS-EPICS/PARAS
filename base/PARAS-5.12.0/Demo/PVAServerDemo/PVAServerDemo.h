/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file PVAServerDemo.h
 * @brief The demo IOC object: parses a .db (from a file, or from text on
 *        targets without a file system), loads the records into the IOC in the
 *        EPICS iocInit order, starts the PVA TCP and UDP servers and runs them
 *        until stop().
 */
#ifndef PVA_SERVER_DEMO_H
#define PVA_SERVER_DEMO_H

#include "PVDatabase.h"
#include "PVAUDP.h"
#include "PARASIOC.h"
#include "MonitorFanout.h"

/**
 * @brief The demo IOC: parses a .db, loads the records into the IOC in the
 *        iocInit order and serves them over pvAccess.
 */
class PVAServerDemo
{
public:
    /**
     * @brief The PVA TCP port served (a free one if the requested port was
     *        taken).
     */
    uint16_t tcpPort() const { return server.tcpPort(); }
    PVAServerDemo();
    ~PVAServerDemo();

    bool loadDatabase(const char *filename);
    /**
     * @brief From database text in memory; `name` is used in messages only.
     */
    bool loadDatabaseText(const char *text, const char *name);
    bool start(uint16_t tcpPort = 5075, uint16_t udpPort = 5076);
    void run();
    void stop();
    /** @brief The IOC core. */
    PARASIOC& getPARASIOC() { return parasIOC; }
    /** @brief The record database. */
    PVDatabase& getDatabase() { return database; }
    /**
     * @brief Monitor events of the IOC (EPICS semantics: MDEL/ADEL, alarm).
     *
     * PVA is a listener; another protocol server can add its own listener here,
     * before start().
     */
    paras::MonitorFanout& getMonitorFanout() { return fanout; }

private:
    PVDatabase database;
    PVAUDP server;
    PARASIOC parasIOC;
    paras::MonitorFanout fanout;
    bool running;

    bool createRecordsFromDatabase(const char *filename);
    bool loadRecords(const std::vector<DBRecordDef>& records, const char *filename);
};

#endif
