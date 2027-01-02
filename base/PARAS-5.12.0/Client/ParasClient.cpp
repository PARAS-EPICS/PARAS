// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ParasClient.cpp
 * @brief PARAS client core: Channel Access and pvAccess client for any C++
 *        application.
 *
 * Implements ParasClient.h.
 */
#include "ParasClient.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include "OSALSocket.h"

namespace paras {
namespace client {

double Value::toDouble() const
{
    if(kind_ == STRING)
    {
        if(strings_.empty())
            return 0.0;
        char* end = 0;
        const double v = std::strtod(strings_[0].c_str(), &end);
        return end == strings_[0].c_str() ? 0.0 : v;
    }
    return numbers_.empty() ? 0.0 : numbers_[0];
}

/**
 * @brief The value as text: a string as it is, an enum as its choice, a number
 *        (the first element of an array) with %g.
 */
std::string Value::toString() const
{
    if(kind_ == STRING)
        return strings_.empty() ? std::string() : strings_[0];
    if(numbers_.empty())
        return std::string();
    if(kind_ == ENUM)
    {
        const int i = index();
        if(i >= 0 && static_cast<std::size_t>(i) < strings_.size())
            return strings_[i];
    }
    char buf[40];
    std::snprintf(buf, sizeof buf, "%g", numbers_[0]);
    return buf;
}

/**
 * @brief No units, precision -1, no limits (alarm limits NaN), no enum states.
 */
Display::Display()
    : units(), precision(-1), lowDisplay(0), highDisplay(0),
      lowAlarm(NAN), lowWarning(NAN), highWarning(NAN), highAlarm(NAN),
      lowControl(0), highControl(0), enumStrings(), description()
{
}

/**
 * @brief The defaults (CA port 5064, PVA ports 5075/5076, automatic address
 *        lists, default provider ca), this host's and user's names, then the
 *        EPICS_CA_* and EPICS_PVA_* environment variables.
 */
Config::Config()
    : caAddressList(), caAutoAddressList(true), caServerPort(5064),
      caMaxSearchPeriod(5.0), connectionTimeout(30.0), hostName(), userName(),
      pvaAddressList(), pvaAutoAddressList(true), pvaBroadcastPort(5076), pvaServerPort(5075),
      defaultProvider("ca"), pvaTlsKeychain(), pvaTlsPasswordFile(), pvaTlsNoRevocationCheck(false),
      pvaTlsOnly(false), pvaTlsStatusWait(20.0)
{
    char host[256];
    if(pva::osal::hostName(host, sizeof host))
        hostName = host;
    const char* user = std::getenv("USER");
    userName = user ? user : "paras";
}

/**
 * @brief The client reads the same environment variables as EPICS clients
 *        (EPICS_CA_ADDR_LIST, EPICS_CA_AUTO_ADDR_LIST, EPICS_PVA_ADDR_LIST
 *        ...), so it finds IOCs the same way caget and pvget do.
 */
Config Config::fromEnvironment()
{
    Config c;
    if(const char* list = std::getenv("EPICS_CA_ADDR_LIST"))
    {
        std::istringstream in(list);
        std::string a;
        while(in >> a)
            c.caAddressList.push_back(a);
    }
    if(const char* autoList = std::getenv("EPICS_CA_AUTO_ADDR_LIST"))
    {
        const std::string v(autoList);
        c.caAutoAddressList = !(v == "NO" || v == "no" || v == "No");
    }
    if(const char* port = std::getenv("EPICS_CA_SERVER_PORT"))
    {
        const long p = std::strtol(port, 0, 10);
        if(p > 0 && p < 65536)
            c.caServerPort = static_cast<uint16_t>(p);
    }
    if(const char* period = std::getenv("EPICS_CA_MAX_SEARCH_PERIOD"))
    {
        const double v = std::strtod(period, 0);
        if(v >= 0.1)
            c.caMaxSearchPeriod = v;
    }
    if(const char* tmo = std::getenv("EPICS_CA_CONN_TMO"))
    {
        const double v = std::strtod(tmo, 0);
        if(v >= 1.0)
            c.connectionTimeout = v;
    }
    if(const char* list = std::getenv("EPICS_PVA_ADDR_LIST"))
    {
        std::istringstream in(list);
        std::string a;
        while(in >> a)
            c.pvaAddressList.push_back(a);
    }
    if(const char* autoList = std::getenv("EPICS_PVA_AUTO_ADDR_LIST"))
    {
        const std::string v(autoList);
        c.pvaAutoAddressList = !(v == "NO" || v == "no" || v == "No");
    }
    if(const char* port = std::getenv("EPICS_PVA_BROADCAST_PORT"))
    {
        const long p = std::strtol(port, 0, 10);
        if(p > 0 && p < 65536)
            c.pvaBroadcastPort = static_cast<uint16_t>(p);
    }
    if(const char* port = std::getenv("EPICS_PVA_SERVER_PORT"))
    {
        const long p = std::strtol(port, 0, 10);
        if(p > 0 && p < 65536)
            c.pvaServerPort = static_cast<uint16_t>(p);
    }
    if(const char* provider = std::getenv("PARAS_CLIENT_PROVIDER"))
    {
        const std::string v(provider);
        if(v == "pva" || v == "ca")
            c.defaultProvider = v;
    }
    if(const char* keychain = std::getenv("EPICS_PVA_TLS_KEYCHAIN"))
        c.pvaTlsKeychain = keychain;
    if(const char* pwd = std::getenv("EPICS_PVA_TLS_KEYCHAIN_PWD_FILE"))
        c.pvaTlsPasswordFile = pwd;
    if(const char* options = std::getenv("EPICS_PVA_TLS_OPTIONS"))
    {
        std::istringstream in(options);
        std::string word;
        while(in >> word)
            if(word == "no_revocation_check")
                c.pvaTlsNoRevocationCheck = true;
    }
    if(const char* only = std::getenv("PARAS_CLIENT_TLS_ONLY"))
    {
        const std::string v(only);
        c.pvaTlsOnly = v == "YES" || v == "yes" || v == "Yes" || v == "1";
    }
    if(const char* wait = std::getenv("PARAS_SPVA_ADMISSION_WAIT_MS"))
    {
        const double ms = std::strtod(wait, 0);
        if(ms >= 0)
            c.pvaTlsStatusWait = ms / 1000.0;
    }
    return c;
}

} // namespace client
} // namespace paras
