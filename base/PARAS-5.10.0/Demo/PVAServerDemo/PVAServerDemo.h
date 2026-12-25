/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PVA_SERVER_DEMO_H
#define PVA_SERVER_DEMO_H

#include "PVDatabase.h"
#include "PVAUDP.h"
#include "PARASIOC.h"
#include "MonitorFanout.h"

class PVAServerDemo
{
public:
    /* The PVA TCP port served (a free one if the requested port was taken). */
    uint16_t tcpPort() const { return server.tcpPort(); }
    PVAServerDemo();
    ~PVAServerDemo();

    bool loadDatabase(const char *filename);
    /* From database text in memory; `name` is used in messages only. */
    bool loadDatabaseText(const char *text, const char *name);
    bool start(uint16_t tcpPort = 5075, uint16_t udpPort = 5076);
    void run();
    void stop();
    PARASIOC& getPARASIOC() { return parasIOC; }
    PVDatabase& getDatabase() { return database; }
    /* Monitor events of the IOC (EPICS semantics: MDEL/ADEL, alarm). PVA is
     * a listener; another protocol server can add its own listener here,
     * before start(). */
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
