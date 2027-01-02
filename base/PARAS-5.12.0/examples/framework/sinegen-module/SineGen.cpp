// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file SineGen.cpp
 * @brief sinegen: an example PARAS-FRAMEWORK support module, built outside the
 *        PARAS tree.
 *
 * It simulates signal generators:
 *
 *   record(ai, "$(P)SIG")  { field(DTYP, "Sine Generator") field(INP, "\@G1 amp=10 period=5")
 *                            field(SCAN, ".1 second") }
 *   record(ao, "$(P)AMP")  { field(DTYP, "Sine Generator") field(OUT, "\@G1 amp") }
 *   record(ao, "$(P)OFS")  { field(DTYP, "Sine Generator") field(OUT, "\@G1 offset") }
 *
 * The ai reads offset + amp * sin(2 pi t / period) of generator G1; the ao
 * records change its parameters. Several records may share a generator.
 */
#include <paras/ParasFramework.h>
#include <PVRecord.h>
#include <PVALog.h>

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <map>
#include <mutex>
#include <sstream>
#include <string>

namespace {

/** @brief One sine generator's settings. */
struct Generator
{
    double amp = 1.0, period = 1.0, offset = 0.0;
};

std::mutex g_lock;
std::map<std::string, Generator> g_generators;   ///< by name

/** @brief Monotonic time in seconds. */
double nowSeconds()
{
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

/**
 * @brief "\@G1 amp=10 period=5" -> name G1 and settings (applied to the
 *        generator).
 */
bool parseLink(const std::string& link, std::string& name, std::string& rest)
{
    std::string text = link;
    if(!text.empty() && text[0] == '@')
        text.erase(0, 1);
    std::istringstream in(text);
    if(!(in >> name))
        return false;
    std::getline(in, rest);
    return true;
}

/**
 * @brief Per-record data: the generator's name and, for ao, the setting it
 *        writes.
 */
struct Private
{
    std::string generator;
    std::string parameter;   ///< ao: amp | period | offset
};

/**
 * @brief DTYP "Sine Generator" for ai: the generator's value at the current
 *        time.
 */
class DevSineAi : public DeviceSupport
{
public:
    bool acceptsInputLink() const override { return true; }
    void* createPrivateData(PVRecord&) override { return new Private(); }
    void destroyPrivateData(void* p) override { delete static_cast<Private*>(p); }

    long initRecord(PVRecord& record, void* data) override
    {
        Private* p = static_cast<Private*>(data);
        std::string settings;
        if(!parseLink(record.deviceInput, p->generator, settings))
        {
            PVA_LOG(LogLevel::ERROR, "%s: INP must be \"@<generator> [amp=..] [period=..] [offset=..]\"",
                    record.name.c_str());
            return -1;
        }
        std::lock_guard<std::mutex> lock(g_lock);
        Generator& g = g_generators[p->generator];
        std::istringstream in(settings);
        std::string item;
        while(in >> item)
        {
            const std::size_t eq = item.find('=');
            if(eq == std::string::npos)
                continue;
            const std::string key = item.substr(0, eq);
            const double v = std::atof(item.c_str() + eq + 1);
            if(key == "amp") g.amp = v;
            else if(key == "period" && v > 0) g.period = v;
            else if(key == "offset") g.offset = v;
        }
        return 0;
    }

    long read(PVRecord& record, void* data) override
    {
        Private* p = static_cast<Private*>(data);
        Generator g;
        {
            std::lock_guard<std::mutex> lock(g_lock);
            g = g_generators[p->generator];
        }
        const double v = g.offset + g.amp * std::sin(2.0 * 3.14159265358979323846 * nowSeconds() / g.period);
        return record.value.setFloat64("value", v) ? 0 : -1;
    }
};

/**
 * @brief DTYP "Sine Generator" for ao: writes amp, period or offset of a
 *        generator.
 */
class DevSineAo : public DeviceSupport
{
public:
    bool acceptsOutputLink() const override { return true; }
    void* createPrivateData(PVRecord&) override { return new Private(); }
    void destroyPrivateData(void* p) override { delete static_cast<Private*>(p); }

    long initRecord(PVRecord& record, void* data) override
    {
        Private* p = static_cast<Private*>(data);
        std::string rest;
        if(!parseLink(record.deviceOutput, p->generator, rest))
            return -1;
        std::istringstream in(rest);
        in >> p->parameter;
        if(p->parameter != "amp" && p->parameter != "period" && p->parameter != "offset")
        {
            PVA_LOG(LogLevel::ERROR, "%s: OUT must be \"@<generator> amp|period|offset\"", record.name.c_str());
            return -1;
        }
        return 0;
    }

    long write(PVRecord& record, void* data) override
    {
        Private* p = static_cast<Private*>(data);
        const PVValue::Node* node = record.value.find("value");
        if(node == 0)
            return -1;
        const double v = node->float64Value;
        std::lock_guard<std::mutex> lock(g_lock);
        Generator& g = g_generators[p->generator];
        if(p->parameter == "amp") g.amp = v;
        else if(p->parameter == "period") { if(v <= 0) return -1; g.period = v; }
        else g.offset = v;
        return 0;
    }
};

DevSineAi s_sineAi;   ///< static lifetime: the framework keeps plain pointers
DevSineAo s_sineAo;

} // namespace

/**
 * @brief Module sinegen 1.0.0: registers the two device supports and their
 *        device() lines.
 */
PARAS_MODULE(sinegen, "1.0.0")
{
    module.deviceSupport("devSineGenAi", &s_sineAi);
    module.deviceSupport("devSineGenAo", &s_sineAo);
    module.dbd("device(ai, CONSTANT, devSineGenAi, \"Sine Generator\")\n"
               "device(ao, CONSTANT, devSineGenAo, \"Sine Generator\")\n");
    return true;
}
