// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file WaveformLoadGenerator.cpp
 * @brief WaveformLoadGenerator: writes waveforms to PVs at a fixed rate with
 *        the PARAS client, for the archiver load test
 *        (tests/archiver_load_test.py).
 *
 *   WaveformLoadGenerator --pvs A,B,C,D --points 4096 --rate 50 --seconds 600 [--protocol pva]
 *
 * Element 0 of every waveform is its sequence number (1, 2, ...) per PV, so
 * the archive can be checked for gaps; the rest is a sine. Puts are issued
 * on a fixed schedule without waiting for each other; at the end it prints
 * one JSON line: {"pv": puts completed, ...} and late/failed counts.
 */
#include "ParasClient.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace paras;

/**
 * @brief WaveformLoadGenerator: writes waveforms at a fixed rate and prints one
 *        JSON line of counts (archiver load test).
 */
int main(int argc, char** argv)
{
    std::vector<std::string> pvs;
    std::size_t points = 4096;
    double rate = 50, seconds = 60;
    std::string protocol = "pva";
    for(int i = 1; i + 1 < argc; i += 2)
    {
        const std::string a = argv[i], v = argv[i + 1];
        if(a == "--pvs")
        {
            std::size_t s = 0;
            while(s <= v.size())
            {
                const std::size_t c = v.find(',', s);
                const std::string n = v.substr(s, c == std::string::npos ? std::string::npos : c - s);
                if(!n.empty())
                    pvs.push_back(n);
                if(c == std::string::npos)
                    break;
                s = c + 1;
            }
        }
        else if(a == "--points") points = static_cast<std::size_t>(std::atol(v.c_str()));
        else if(a == "--rate") rate = std::atof(v.c_str());
        else if(a == "--seconds") seconds = std::atof(v.c_str());
        else if(a == "--protocol") protocol = v;
    }
    if(pvs.empty() || points == 0 || rate <= 0)
    {
        std::fprintf(stderr, "usage: WaveformLoadGenerator --pvs A,B --points N --rate HZ --seconds S\n");
        return 2;
    }
    client::Context context;
    std::vector<std::shared_ptr<client::Channel> > channels;
    for(std::size_t i = 0; i < pvs.size(); ++i)
        channels.push_back(context.channel(protocol + "://" + pvs[i]));
    for(int t = 0; t < 500; ++t)
    {
        bool all = true;
        for(std::size_t i = 0; i < channels.size(); ++i)
            all = all && channels[i]->connected();
        if(all)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    std::vector<std::shared_ptr<std::atomic<uint64_t> > > done, failed;
    for(std::size_t i = 0; i < pvs.size(); ++i)
    {
        done.push_back(std::make_shared<std::atomic<uint64_t> >(0));
        failed.push_back(std::make_shared<std::atomic<uint64_t> >(0));
    }
    std::vector<double> base(points);
    for(std::size_t k = 0; k < points; ++k)
        base[k] = std::sin(k * 0.0031) * 0.75;
    const auto period = std::chrono::duration<double>(1.0 / rate);
    const auto start = std::chrono::steady_clock::now();
    const uint64_t total = static_cast<uint64_t>(seconds * rate);
    uint64_t late = 0, refused = 0;
    for(uint64_t n = 1; n <= total; ++n)
    {
        const auto due = start + std::chrono::duration_cast<std::chrono::steady_clock::duration>(period * (n - 1));
        if(std::chrono::steady_clock::now() > due + period)
            ++late;
        std::this_thread::sleep_until(due);
        for(std::size_t i = 0; i < channels.size(); ++i)
        {
            std::vector<double> wf = base;
            wf[0] = static_cast<double>(n);
            wf[1] = static_cast<double>(i);
            std::shared_ptr<std::atomic<uint64_t> > ok = done[i], bad = failed[i];
            if(!channels[i]->put(client::Value(wf), [ok, bad](const client::Status& s) {
                   if(s.ok)
                       ++*ok;
                   else
                       ++*bad;
               }))
                ++refused;
        }
    }
    std::this_thread::sleep_for(std::chrono::seconds(2));          // last completions
    std::string out = "{";
    for(std::size_t i = 0; i < pvs.size(); ++i)
        out += (i ? ",\"" : "\"") + pvs[i] + "\":" + std::to_string(done[i]->load());
    uint64_t f = 0;
    for(std::size_t i = 0; i < failed.size(); ++i)
        f += failed[i]->load();
    out += ",\"_scheduled\":" + std::to_string(total) + ",\"_late\":" + std::to_string(late) +
           ",\"_failed\":" + std::to_string(f) + ",\"_refused\":" + std::to_string(refused) + "}";
    std::printf("%s\n", out.c_str());
    context.close();
    return 0;
}
