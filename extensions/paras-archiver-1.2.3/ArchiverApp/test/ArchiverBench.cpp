// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ArchiverBench.cpp
 * @brief Archiver throughput benchmark.
 *
 *     ArchiverBench \<ca|pva> \<records> \<seconds> \<memory|files|mongodb> [uri]
 *
 * Archives BENCH:C0 .. BENCH:C\<records-1> (calc records counting up on a
 * PARAS IOC, see tests/archiver_bench.py) by monitor and reports the
 * updates the IOC made, the updates received, the documents stored, the
 * documents per second, and the archiver's CPU time. "memory" counts
 * documents only (the archiver alone); "files" and "mongodb" store them.
 */
#include "Archiver.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace paras;
using namespace paras::archiver;

/** @brief A storage that only counts what it gets. */
class CountingStorage : public Storage
{
public:
    std::atomic<uint64_t> count{0};
    bool write(const std::vector<std::string>& documents, std::string&) override
    {
        count += documents.size();
        return true;
    }
    std::string describe() const override { return "memory (count only)"; }
};

/** @brief CPU time used, in seconds. */
static double cpuSeconds()
{
    return static_cast<double>(std::clock()) / CLOCKS_PER_SEC;
}

int main(int argc, char** argv)
{
    if(argc < 5)
    {
        std::fprintf(stderr, "usage: ArchiverBench <ca|pva> <records> <seconds> <memory|files|mongodb> [uri]\n");
        return 2;
    }
    const std::string protocol = argv[1];
    const int records = std::atoi(argv[2]);
    const double seconds = std::atof(argv[3]);
    const std::string storageType = argv[4];
    const std::string uri = argc > 5 ? argv[5] : "mongodb://localhost:27017";

    // ---- document building alone ---------------------------------------------------
    {
        Config c;
        PVConfig pv;
        pv.name = "BENCH:C0";
        pv.protocol = protocol;
        client::Data d;
        d.value = client::Value(12345.678);
        d.time.secondsPastEpoch = 1794400000;
        d.time.nanoseconds = 123456789;
        d.alarm.message = "NO_ALARM";
        const int n = 200000;
        const auto t0 = std::chrono::steady_clock::now();
        std::size_t bytes = 0;
        for(int i = 0; i < n; ++i)
            bytes += makeDocument(c, pv, "value", &d, 1794400000.5).size();
        const double dt = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        std::printf("document building: %.0f documents/s on one core (%zu bytes each)\n", n / dt, bytes / n);
    }

    // ---- end to end ------------------------------------------------------------------
    std::string json = "{\"name\": \"bench\", \"default_protocol\": \"" + protocol + "\", \"storage\": {\"type\": \"" +
                       (storageType == "memory" ? std::string("files") : storageType) +
                       "\", \"uri\": \"" + uri + "\", \"database\": \"paras_archiver_bench\", \"collection\": \"bench_" +
                       std::to_string(static_cast<long long>(std::time(0))) +
                       "\", \"directory\": \"/tmp/paras-archiver-bench\", \"spool_directory\": \"/tmp/paras-archiver-bench-spool\","
                       " \"batch_size\": 1000, \"flush_seconds\": 0.5}, \"pvs\": [";
    for(int i = 0; i < records; ++i)
        json += (i ? ",\"BENCH:C" : "\"BENCH:C") + std::to_string(i) + "\"";
    json += "]}";
    Config config;
    std::string error;
    if(!parseConfig(json, config, error))
    {
        std::fprintf(stderr, "config: %s\n", error.c_str());
        return 1;
    }
    std::unique_ptr<Storage> storage;
    CountingStorage* counter = 0;
    if(storageType == "memory")
        storage.reset(counter = new CountingStorage());
    else if(storageType == "files")
        storage = makeFileStorage(config.storage.directory);
    else
        storage = makeMongoStorage(config.storage, error);
    if(!storage)
    {
        std::fprintf(stderr, "storage: %s\n", error.c_str());
        return 1;
    }

    /* The IOC's own count: each record's value = number of times it processed. */
    client::Context ctx;
    std::vector<std::shared_ptr<client::Channel> > probes;
    for(int i = 0; i < records; ++i)
        probes.push_back(ctx.channel("ca://BENCH:C" + std::to_string(i)));
    const auto readAll = [&]() {
        std::vector<double> v(records, -1.0);
        std::mutex m;
        std::atomic<int> done(0);
        for(int i = 0; i < records; ++i)
            probes[i]->get([&, i](const client::Status& s, const client::Data& d) {
                if(s.ok) { std::lock_guard<std::mutex> l(m); v[i] = d.value.toDouble(); }
                ++done;
            });
        for(int k = 0; k < 500 && done.load() < records; ++k)
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        double sum = 0;
        for(double x : v) sum += x;
        return sum;
    };

    Archiver archiver(config, std::move(storage));
    archiver.start();
    for(int k = 0; k < 1000 && archiver.statistics().connected < static_cast<std::size_t>(records); ++k)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    for(int k = 0; k < 1000; ++k)
    {
        bool all = true;
        for(auto& p : probes) if(!p->connected()) all = false;
        if(all) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(500));   // initial updates out of the way

    const Statistics s0 = archiver.statistics();
    const double ioc0 = readAll();
    const double cpu0 = cpuSeconds();
    const auto t0 = std::chrono::steady_clock::now();
    std::this_thread::sleep_for(std::chrono::duration<double>(seconds));
    const double ioc1 = readAll();
    const Statistics s1 = archiver.statistics();
    const double dt = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    const double cpu = cpuSeconds() - cpu0;
    archiver.stop();
    const Statistics s2 = archiver.statistics();

    const double made = ioc1 - ioc0;
    const double received = static_cast<double>(s1.received - s0.received);
    std::printf("%s, %d records, %.1f s, storage %s:\n", protocol.c_str(), records, dt, storageType.c_str());
    std::printf("  IOC updates      %10.0f  (%8.0f /s)\n", made, made / dt);
    std::printf("  received         %10.0f  (%8.0f /s)  %.2f %% of the IOC updates\n", received, received / dt,
                made > 0 ? 100.0 * received / made : 0.0);
    std::printf("  stored (total)   %10llu  dropped %llu, spooled %llu, queue at the end %zu\n",
                (unsigned long long)s2.stored, (unsigned long long)s2.dropped, (unsigned long long)s2.spooled, s1.queued);
    std::printf("  CPU              %.2f s per s of run (%.0f %% of one core, archiver and its client)\n",
                cpu / dt, 100.0 * cpu / dt);
    return 0;
}
