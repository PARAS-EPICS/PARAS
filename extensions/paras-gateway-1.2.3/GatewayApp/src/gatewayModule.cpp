// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file gatewayModule.cpp
 * @brief The "Gateway" device support as a PARAS support module
 *        (ParasModule.h): implementations devAiGateway ... devWaveformGateway,
 *        DTYP "Gateway".
 */
#include "DevGateway.h"
#include "ParasModule.h"

#ifndef APP_VERSION
#define APP_VERSION "0.0.0"
#endif

namespace {
/**
 * @brief One DevGateway object per record type; Kind tells each what value type
 *        it copies.
 *
 * The table below registers them and builds the .dbd lines, so a database can
 * say DTYP "Gateway" on any of these record types.
 */
DevGateway s_ai(DevGateway::Ai);
DevGateway s_ao(DevGateway::Ao);
DevGateway s_bi(DevGateway::Bi);
DevGateway s_bo(DevGateway::Bo);
DevGateway s_longin(DevGateway::Longin);
DevGateway s_longout(DevGateway::Longout);
DevGateway s_mbbi(DevGateway::Mbbi);
DevGateway s_mbbo(DevGateway::Mbbo);
DevGateway s_waveform(DevGateway::Waveform);

/**
 * @brief One device support of the module: record type, implementation name and
 *        object.
 */
struct Entry { const char* record; const char* name; DevGateway* impl; };
const Entry kEntries[] = {
    { "ai", "devAiGateway", &s_ai },
    { "ao", "devAoGateway", &s_ao },
    { "bi", "devBiGateway", &s_bi },
    { "bo", "devBoGateway", &s_bo },
    { "longin", "devLonginGateway", &s_longin },
    { "longout", "devLongoutGateway", &s_longout },
    { "mbbi", "devMbbiGateway", &s_mbbi },
    { "mbbo", "devMbboGateway", &s_mbbo },
    { "waveform", "devWaveformGateway", &s_waveform },
};
} // namespace

/**
 * @brief Module gateway: registers a "Gateway" device support for each record
 *        type, and its device() lines.
 */
PARAS_MODULE(gateway, APP_VERSION)
{
    std::string dbd;
    for(const Entry& e : kEntries)
    {
        if(!module.deviceSupport(e.name, e.impl))
            return false;
        dbd += std::string("device(") + e.record + ", CONSTANT, " + e.name + ", \"Gateway\")\n";
    }
    module.dbd(dbd);
    return true;
}
