// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file CAShell.cpp
 * @brief Shell commands for the CA server: casr (report, like EPICS's casr) and
 *        catrace (log every request).
 */
#include "CAShell.h"

#include "paras_config.h"

#if PARAS_SHELL

#include "CAServer.h"
#include "../Shell/CommandRegistry.h"

#include <cstdlib>

namespace paras {
namespace ca {

using shell::CommandContext;
using shell::CommandInfo;

/**
 * @brief Shell commands casr [level] (CA server report; level 1 lists channels)
 *        and catrace [0|1] (log searches, connections, channel creations).
 */
void registerCACommands(shell::CommandRegistry& registry, CAServer& server)
{
    std::string error;

    CommandInfo casr;
    casr.name = "casr";
    casr.usage = "casr [level]";
    casr.description = "Channel Access server report (level 1: list channels)";
    casr.handler = [&server](const std::vector<std::string>& args, const CommandContext& context) -> int
    {
        if(args.size() > 2)
        {
            context.write("Usage: casr [level]\n");
            return 1;
        }
        const int level = (args.size() == 2) ? std::atoi(args[1].c_str()) : 0;
        context.write(server.report(level));
        return 0;
    };
    registry.add(casr, &error);

    CommandInfo trace;
    trace.name = "catrace";
    trace.usage = "catrace [0|1]";
    trace.description = "Log CA searches, connections and channel creations with time stamps";
    trace.handler = [&server](const std::vector<std::string>& args, const CommandContext& context) -> int
    {
        if(args.size() == 2 && (args[1] == "0" || args[1] == "1"))
            server.setTrace(args[1] == "1");
        else if(args.size() != 1)
        {
            context.write("Usage: catrace [0|1]\n");
            return 1;
        }
        context.write(std::string("CA trace ") + (server.tracing() ? "on" : "off") + "\n");
        return 0;
    };
    registry.add(trace, &error);
}

} // namespace ca
} // namespace paras

#else

namespace paras { namespace ca {
void registerCACommands(shell::CommandRegistry&, CAServer&) {}
} }

#endif
