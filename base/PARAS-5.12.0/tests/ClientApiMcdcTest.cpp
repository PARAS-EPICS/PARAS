// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ClientApiMcdcTest.cpp
 * @brief ClientApiMcdcTest: the client library's plain API
 *        (Client/ParasClient.cpp) with inputs chosen for MC/DC:
 *        Config::fromEnvironment for every variable (set, unset, each accepted
 *        spelling, out-of-range values) and Value::toString for each kind.
 */
#include "ParasClient.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace paras::client;

static int g_checks = 0, g_failures = 0;
#define CHECK(cond) do { ++g_checks; if(!(cond)) { ++g_failures; \
    std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while(0)

static const char* kVars[] = { "EPICS_CA_ADDR_LIST", "EPICS_CA_AUTO_ADDR_LIST", "EPICS_CA_SERVER_PORT",
                               "EPICS_CA_MAX_SEARCH_PERIOD", "EPICS_CA_CONN_TMO", "EPICS_PVA_ADDR_LIST",
                               "EPICS_PVA_AUTO_ADDR_LIST", "EPICS_PVA_BROADCAST_PORT", "EPICS_PVA_SERVER_PORT",
                               "PARAS_CLIENT_PROVIDER" };

/** @brief Unset every client environment variable. */
static void clearAll()
{
    for(const char* v : kVars)
        ::unsetenv(v);
}

/** @brief The client configuration with only `name`=`value` set. */
static Config with(const char* name, const char* value)
{
    clearAll();
    ::setenv(name, value, 1);
    return Config::fromEnvironment();
}

/** @brief Checks: config. */
static void configTests()
{
    clearAll();
    const Config d = Config::fromEnvironment();
    CHECK(d.caAddressList.empty() && d.caAutoAddressList && d.caServerPort == 5064 && d.pvaServerPort == 5075);
    CHECK(d.pvaBroadcastPort == 5076 && d.defaultProvider == "ca" && d.pvaAutoAddressList);
    CHECK(!d.hostName.empty() && !d.userName.empty());

    CHECK(with("EPICS_CA_ADDR_LIST", " 10.0.0.1  10.0.0.2:5070 ").caAddressList.size() == 2);
    CHECK(with("EPICS_PVA_ADDR_LIST", "a b c").pvaAddressList.size() == 3);
    /* Auto address list: each spelling of NO, and other words. */
    for(const char* no : { "NO", "no", "No" })
    {
        CHECK(!with("EPICS_CA_AUTO_ADDR_LIST", no).caAutoAddressList);
        CHECK(!with("EPICS_PVA_AUTO_ADDR_LIST", no).pvaAutoAddressList);
    }
    CHECK(with("EPICS_CA_AUTO_ADDR_LIST", "YES").caAutoAddressList);
    CHECK(with("EPICS_PVA_AUTO_ADDR_LIST", "nO").pvaAutoAddressList);
    /* Ports: in range, 0, negative, 65536, not a number. */
    const char* ports[] = { "EPICS_CA_SERVER_PORT", "EPICS_PVA_BROADCAST_PORT", "EPICS_PVA_SERVER_PORT" };
    for(const char* p : ports)
    {
        const Config def = with(p, "x");
        auto port = [&](const Config& c) {
            return std::string(p) == "EPICS_CA_SERVER_PORT" ? c.caServerPort
                 : std::string(p) == "EPICS_PVA_BROADCAST_PORT" ? c.pvaBroadcastPort : c.pvaServerPort;
        };
        CHECK(port(with(p, "6000")) == 6000);
        CHECK(port(with(p, "65535")) == 65535);
        CHECK(port(with(p, "0")) == port(def) && port(with(p, "-5")) == port(def) && port(with(p, "65536")) == port(def));
    }
    CHECK(with("EPICS_CA_MAX_SEARCH_PERIOD", "2.5").caMaxSearchPeriod == 2.5);
    CHECK(with("EPICS_CA_MAX_SEARCH_PERIOD", "0.01").caMaxSearchPeriod == 5.0);
    CHECK(with("EPICS_CA_CONN_TMO", "10").connectionTimeout == 10);
    CHECK(with("EPICS_CA_CONN_TMO", "0.5").connectionTimeout == 30);
    CHECK(with("PARAS_CLIENT_PROVIDER", "pva").defaultProvider == "pva");
    CHECK(with("PARAS_CLIENT_PROVIDER", "ca").defaultProvider == "ca");
    CHECK(with("PARAS_CLIENT_PROVIDER", "http").defaultProvider == "ca");
    clearAll();
}

/** @brief Checks: value. */
static void valueTests()
{
    CHECK(Value().toString().empty() && Value().empty());
    CHECK(Value(std::string("abc")).toString() == "abc" && Value(std::vector<std::string>()).toString().empty());
    CHECK(Value(2.5).toString() == "2.5" && Value(std::vector<double>()).toString().empty());
    CHECK(Value::enumIndex(1, { "a", "b" }).toString() == "b");
    CHECK(Value::enumIndex(2, { "a", "b" }).toString() == "2");      // beyond the states: the number
    CHECK(Value::enumIndex(-1, { "a", "b" }).toString() == "-1");
    CHECK(Value::enumIndex(0, {}).toString() == "0");
}

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    configTests();
    valueTests();
    if(g_failures)
    {
        std::printf("ClientApiMcdcTest: FAIL (%d of %d checks)\n", g_failures, g_checks);
        return 1;
    }
    std::printf("ClientApiMcdcTest: PASS (%d checks: configuration from the environment, value text)\n", g_checks);
    return 0;
}
