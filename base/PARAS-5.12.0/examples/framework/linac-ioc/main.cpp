// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file main.cpp
 * @brief linac-ioc: an example application on the installed PARAS-FRAMEWORK,
 *        built outside the PARAS tree.
 *
 * It uses the paras::Ioc API, the external support module "sinegen", a database
 * template loaded twice with macros, and adds its own shell command.
 *
 *   ./linac-ioc [--no-shell]
 */
#include <paras/ParasFramework.h>
#include <Shell/CommandRegistry.h>

#include <cstring>

PARAS_USE_MODULE(sinegen);

/**
 * @brief linac-ioc: an IOC made with paras::Ioc in a few lines: the sinegen
 *        module, db/linac.db, then the shell (--no-shell: run until stopped).
 */
int main(int argc, char** argv)
{
    paras::IocConfig config = paras::IocConfig::fromEnvironment();
    for(int i = 1; i < argc; ++i)
        if(std::strcmp(argv[i], "--no-shell") == 0)
            config.shell = false;

    paras::Ioc ioc(config);
    if(!ioc.addModule(PARAS_MODULE_REF(sinegen)))
        return 1;

    const char* db = "db/linac.db";
    if(!ioc.loadDatabase(db, "P=LINAC:CAV1:,G=G1,AMP=10") ||
       !ioc.loadDatabase(db, "P=LINAC:CAV2:,G=G2,AMP=4,PERIOD=2"))
        return 1;

#if PARAS_SHELL
    paras::shell::CommandInfo info;
    info.name = "linacInfo";
    info.usage = "linacInfo";
    info.description = "Show what this IOC serves";
    paras::Ioc* self = &ioc;
    info.handler = [self](const std::vector<std::string>&, const paras::shell::CommandContext& ctx)
    {
        ctx.write("linac-ioc on PARAS-FRAMEWORK " PARAS_VERSION ": " +
                  std::to_string(self->recordCount()) + " records, PVA TCP " +
                  std::to_string(self->pvaTcpPort()) + ", CA TCP " + std::to_string(self->caTcpPort()) + "\n");
        return 0;
    };
    ioc.shellCommands().add(info);
#endif

    if(!ioc.start())
        return 1;
    return ioc.run();
}
