// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file MonitorOverrunProbe.cpp
 * @brief Monitor overrun probe (used by tests/monitor_overrun_test.py): a
 *        deliberately slow PVA subscriber to a waveform whose element 0 counts
 *        the puts.
 *
 *   MonitorOverrunProbe PV QUEUE_SIZE SLEEP_MS SECONDS
 *
 * Prints one JSON line: events, gaps (a put missing before an event), flagged
 * (events with the overrun bit), mismatched (gap without the bit or the bit
 * without a gap), highest sequence seen.
 */
#include "ParasClient.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>
#include <thread>

using namespace paras;

/**
 * @brief MonitorOverrunProbe: a deliberately slow subscriber; prints one JSON
 *        line of events, gaps and overrun flags.
 */
int main(int argc, char** argv)
{
    if(argc != 5)
    {
        std::fprintf(stderr, "usage: MonitorOverrunProbe PV QUEUE_SIZE SLEEP_MS SECONDS\n");
        return 2;
    }
    const std::string pv = argv[1];
    client::MonitorOptions options;
    options.queueSize = static_cast<unsigned>(std::atoi(argv[2]));
    const int sleepMs = std::atoi(argv[3]);
    const double seconds = std::atof(argv[4]);

    std::mutex mutex;
    long long last = -1, events = 0, gaps = 0, flagged = 0, mismatched = 0, highest = 0;
    client::Context context;
    std::shared_ptr<client::Channel> channel = context.channel("pva://" + pv);
    std::shared_ptr<client::Subscription> sub = channel->monitor(
        client::kEventValue, [&](const client::Data& d) {
            if(d.value.size() < 1)
                return;                                  // the empty initial waveform
            const long long seq = static_cast<long long>(d.value.numbers()[0]);
            {
                std::lock_guard<std::mutex> lock(mutex);
                if(seq < 1)
                    return;
                const bool gap = last >= 1 && seq > last + 1;
                ++events;
                gaps += gap ? 1 : 0;
                flagged += d.overrun ? 1 : 0;
                // The first event after subscribing may be merged as well.
                if(last >= 1 && gap != d.overrun)
                    ++mismatched;
                last = seq;
                if(seq > highest)
                    highest = seq;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(sleepMs));
        },
        options);
    std::this_thread::sleep_for(std::chrono::duration<double>(seconds));
    std::lock_guard<std::mutex> lock(mutex);
    std::printf("{\"events\":%lld,\"gaps\":%lld,\"flagged\":%lld,\"mismatched\":%lld,\"highest\":%lld}\n",
                events, gaps, flagged, mismatched, highest);
    std::fflush(stdout);
    std::_Exit(0);
}
