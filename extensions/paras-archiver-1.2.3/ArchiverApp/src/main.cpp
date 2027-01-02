// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file main.cpp
 * @brief paras-archiver: logs PVs over Channel Access or pvAccess to
 *        PostgreSQL, Redis, MongoDB, JSON-lines files, or hybrid HDF5 waveforms
 *        + one of those (storage.type; the DBLayer backends built in are listed
 *        by --help).
 *
 *     paras-archiver --config archiver.json [--status-seconds 10] [--status-file status.json]
 *
 * The client finds the IOCs with the usual EPICS_CA_* and EPICS_PVA_*
 * environment. Ctrl-C or SIGTERM stops it after storing (or spooling)
 * everything received.
 */
#include "Archiver.h"
#include "DBJson.h"

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>

using namespace paras::archiver;

static std::atomic<bool> stopRequested(false);
/**
 * @brief A signal handler may do almost nothing safely; it only sets a flag
 *        that the main loop checks every 100 ms.
 *
 * The real shutdown (store or spool what is queued) then happens in normal
 * code.
 */
static void onSignal(int) { stopRequested.store(true); }

/** @brief Print the command line and the storage types built in. */
static void usage()
{
    std::fprintf(stderr, "usage: paras-archiver --config FILE [--status-seconds N] [--status-file FILE]\n  storage types built in:");
    const std::vector<std::string> b = paras::db::availableBackends();
    for(std::size_t i = 0; i < b.size(); ++i)
        std::fprintf(stderr, " %s", b[i].c_str());
    std::fprintf(stderr, "%s\n", hdf5Available() ? " hybrid(HDF5)" : "");
}

/**
 * @brief 1. read and check the configuration, 2. open the storage (fails early if
 * the database cannot be reached), 3. start the archiver threads, 4. print
 * statistics every --status-seconds until Ctrl-C/SIGTERM, 5. stop cleanly.
 */
int main(int argc, char** argv)
{
    std::string configPath;
    double statusSeconds = 10.0;
    std::string statusFile;
    for(int i = 1; i < argc; ++i)
    {
        const std::string a = argv[i];
        if(a == "--config" && i + 1 < argc)
            configPath = argv[++i];
        else if(a == "--status-file" && i + 1 < argc)
            statusFile = argv[++i];
        else if(a == "--status-seconds" && i + 1 < argc)
            statusSeconds = std::strtod(argv[++i], 0);
        else if(a == "--help" || a == "-h")
        {
            usage();
            return 0;
        }
        else
        {
            usage();
            return 2;
        }
    }
    if(configPath.empty())
    {
        usage();
        return 2;
    }

    Config config;
    std::string error;
    if(!loadConfig(configPath, config, error))
    {
        std::fprintf(stderr, "paras-archiver: %s\n", error.c_str());
        return 1;
    }
    std::unique_ptr<Storage> storage = makeStorage(config.storage, error);
    if(!storage)
    {
        std::fprintf(stderr, "paras-archiver: %s\n", error.c_str());
        return 1;
    }

    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);
    std::printf("paras-archiver %s: %zu PVs to %s (spool: %s)\n", config.name.c_str(), config.pvs.size(),
                storage->describe().c_str(), config.storage.spoolDirectory.c_str());
    std::fflush(stdout);

    Archiver archiver(config, std::move(storage));
    archiver.start();
    auto next = std::chrono::steady_clock::now() + std::chrono::duration<double>(statusSeconds);
    auto lastAt = std::chrono::steady_clock::now();
    uint64_t lastStored = 0;
    double lastWrite = 0;
    while(!stopRequested.load())
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        if(statusSeconds > 0 && std::chrono::steady_clock::now() >= next)
        {
            next += std::chrono::duration<double>(statusSeconds);
            const Statistics s = archiver.statistics();
            const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - lastAt).count();
            const double rate = elapsed > 0 ? (s.stored - lastStored) / elapsed : 0;
            const double load = elapsed > 0 ? 100.0 * (s.writeSeconds - lastWrite) / elapsed : 0;
            lastAt = std::chrono::steady_clock::now();
            lastStored = s.stored;
            lastWrite = s.writeSeconds;
            std::printf("connected %zu/%zu  received %llu  stored %llu (%.0f/s, writer %.0f%% busy)  filtered %llu  "
                        "spooled %llu  replayed %llu  dropped %llu  IOC overruns %llu  queued %zu  spool files %zu%s%s%s%s\n",
                        s.connected, s.channels, (unsigned long long)s.received, (unsigned long long)s.stored, rate,
                        load, (unsigned long long)s.filtered, (unsigned long long)s.spooled,
                        (unsigned long long)s.replayed, (unsigned long long)s.dropped,
                        (unsigned long long)s.overruns, s.queued, s.spoolFiles, s.lastMove.empty() ? "" : "  stages: ", s.lastMove.c_str(),
                        s.lastError.empty() ? "" : "  last error: ", s.lastError.c_str());
            if(!statusFile.empty())
            {
                /* For monitoring (and the MASAR viewer's status line): replaced atomically. */
                std::string j = "{\"time\":\"" + paras::db::formatTime(paras::db::nowNs()) + "\",\"archiver\":";
                paras::db::jsonQuote(j, config.name);
                char buf[512];
                std::snprintf(buf, sizeof buf,
                              ",\"connected\":%zu,\"channels\":%zu,\"received\":%llu,\"stored\":%llu,"
                              "\"stored_per_second\":%.1f,\"writer_busy_percent\":%.1f,\"filtered\":%llu,"
                              "\"spooled\":%llu,\"replayed\":%llu,\"dropped\":%llu,\"ioc_overruns\":%llu,\"queued\":%zu,"
                              "\"spool_files\":%zu,",
                              s.connected, s.channels, (unsigned long long)s.received, (unsigned long long)s.stored,
                              rate, load, (unsigned long long)s.filtered, (unsigned long long)s.spooled,
                              (unsigned long long)s.replayed, (unsigned long long)s.dropped,
                              (unsigned long long)s.overruns, s.queued, s.spoolFiles);
                j += buf;
                j += "\"stages\":";
                paras::db::jsonQuote(j, s.lastMove);
                j += ",\"last_error\":";
                paras::db::jsonQuote(j, s.lastError);
                j += "}\n";
                // Write to a temporary file, then rename(): a rename is atomic, so a
                // reader of the status file never sees it half written.
                const std::string tmp = statusFile + ".tmp";
                if(FILE* f = std::fopen(tmp.c_str(), "w"))
                {
                    std::fputs(j.c_str(), f);
                    std::fclose(f);
                    std::rename(tmp.c_str(), statusFile.c_str());
                }
            }
            std::fflush(stdout);
        }
    }
    std::printf("paras-archiver: stopping\n");
    archiver.stop();
    const Statistics s = archiver.statistics();
    std::printf("paras-archiver: stopped; stored %llu, spooled %llu (%zu spool files kept for the next run)\n",
                (unsigned long long)s.stored, (unsigned long long)s.spooled, s.spoolFiles);
    return 0;
}
