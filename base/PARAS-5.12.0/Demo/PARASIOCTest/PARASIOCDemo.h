/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file PARASIOCDemo.h
 * @brief PARASIOCDemo: the IOC object of PARASIOCTest (PARASIOCDemo.cpp): load
 *        a database, start PVA on TCP 5075 / UDP 5076, run until stop().
 */
#include "PVDatabase.h"
#include "PVAUDP.h"
#include "PARASIOC.h"
#include "IOC/IProcessVariable.h"

/**
 * @brief A minimal IOC for tests: a database, the IOC core and a PVA server.
 */
class PARASIOCDemo
{
public:
    PARASIOCDemo();
    ~PARASIOCDemo();

    bool loadDatabase(const char *filename);

    bool start(uint16_t tcpPort = 5075,
               uint16_t udpPort = 5076);

    void run();
    void stop();

private:
    PVDatabase database;
    PARASIOC ioc;
    PVAUDP server;
    bool running;

    bool createRecordsFromDatabase(const char *filename);
};
