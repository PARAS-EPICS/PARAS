// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file paras_archive_service.cpp
 * @brief paras-archive-service: the PARAS archive as a pvAccess RPC service
 *        (MASAR-style retrieval and snapshots) for the Python and Qt snapshot
 *        tools.
 *
 *   paras-archive-service --config archiver.json [--service NAME] [--shell] [-d file.dbd] [db-file...]
 *
 * A PARAS IOC (PARAS-FRAMEWORK) that serves one RPC channel, masar.service
 * in the configuration (default PARAS:ARCHIVE; --service overrides). The
 * archive is the configuration's storage (any DBLayer backend, or hybrid).
 * Database files given are loaded too (e.g. status records). With --shell
 * the IOC shell runs on the console; otherwise it runs until SIGINT/SIGTERM.
 * EPICS_PVA_SERVER_PORT / EPICS_PVA_BROADCAST_PORT choose the ports.
 *
 * See Archiver/Retrieval/ArchiveService.h for the functions and results.
 */
#include "ArchiveService.h"
#include "ParasIoc.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace paras;
using namespace paras::archiver;

int main(int argc, char** argv)
{
    std::string configPath, service;
    bool shell = false;
    std::vector<std::string> dbFiles, dbdFiles;
    for(int i = 1; i < argc; ++i)
    {
        const std::string a = argv[i];
        if(a == "--config" && i + 1 < argc) configPath = argv[++i];
        else if(a == "--service" && i + 1 < argc) service = argv[++i];
        else if(a == "--shell") shell = true;
        else if(a == "-d" && i + 1 < argc) dbdFiles.push_back(argv[++i]);
        else if(a == "--help" || a == "-h")
        {
            std::printf("usage: paras-archive-service --config FILE [--service NAME] [--shell] [-d file.dbd] [db-file...]\n");
            return 0;
        }
        else if(!a.empty() && a[0] == '-')
        {
            std::fprintf(stderr, "paras-archive-service: unknown option %s\n", a.c_str());
            return 2;
        }
        else dbFiles.push_back(a);
    }
    if(configPath.empty())
    {
        std::fprintf(stderr, "usage: paras-archive-service --config FILE [--service NAME] [--shell] [db-file...]\n");
        return 2;
    }
    Config config;
    std::string error;
    if(!loadConfig(configPath, config, error))
    {
        std::fprintf(stderr, "paras-archive-service: %s\n", error.c_str());
        return 1;
    }
    if(!service.empty())
        config.masarService = service;
    std::unique_ptr<db::IArchiveStore> store = openArchive(config.storage, error);
    if(!store)
    {
        std::fprintf(stderr, "paras-archive-service: %s\n", error.c_str());
        return 1;
    }
    const std::string describe = store->describe();
    static ArchiveService* archiveService = 0;          // must outlive the IOC
    archiveService = new ArchiveService(config, std::move(store));

    IocConfig iocConfig = IocConfig::fromEnvironment();
    iocConfig.shell = shell;
    iocConfig.versionText = "paras-archive-service";
    Ioc ioc(iocConfig);
    for(std::size_t i = 0; i < dbdFiles.size(); ++i)
        if(!ioc.loadDbd(dbdFiles[i]))
            return 1;
    for(std::size_t i = 0; i < dbFiles.size(); ++i)
        if(!ioc.loadDatabase(dbFiles[i]))
            return 1;
    if(!RpcServiceRegistry::registerService(config.masarService, archiveService))
    {
        std::fprintf(stderr, "paras-archive-service: cannot register service %s\n", config.masarService.c_str());
        return 1;
    }
    if(!ioc.start())
    {
        std::fprintf(stderr, "paras-archive-service: the IOC did not start\n");
        return 1;
    }
    std::printf("paras-archive-service: %s on pvAccess port %u, archive %s, %zu groups\n",
                config.masarService.c_str(), static_cast<unsigned>(ioc.pvaTcpPort()), describe.c_str(),
                config.groups.size());
    std::fflush(stdout);
    return ioc.run();
}
