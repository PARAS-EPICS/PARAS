// SPDX-License-Identifier: LicenseRef-PARAS
#include "DevBpmSim.h"

#include "IoScan.h"
#include "PVRecord.h"
#include "RecordFields.h"
#include "PVALog.h"
#include "OSALAtomic.h"
#include "OSALMutex.h"
#include "OSALTask.h"
#include "OSALTime.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <string>

namespace osal = pva::osal;

namespace
{

/* One sample of the electronics: its sequence number, trigger time and the
 * noise of the four channels (standard normal). */
struct Sample
{
    Sample() : seq(0) { n[0] = n[1] = n[2] = n[3] = 0.0; }
    uint64_t seq;
    osal::TimeStamp time;
    double n[4];
};

/* Per-record state. */
struct SimChannel
{
    explicit SimChannel(const std::string& name)
        : scanList(name), mutex(osal::createMutex()), task(0), stop(false),
          rate(10.0), k(10.0), noise(0.001), seed(0x2545F4914F6CDD1DULL), fault(false) {}
    paras::IoScanList scanList;   // one acquisition clock -> one scan list
    osal::IMutex* mutex;          // protects latest
    osal::ITask* task;
    osal::Atomic<bool> stop;
    double rate, k, noise;
    uint64_t seed;
    Sample latest;
    bool fault;                   // last read() saw SIMF=1 (read under the record lock)
};

/* xorshift64* and Box-Muller: portable, no <random> state per platform. */
double uniform(uint64_t& s)
{
    s ^= s >> 12; s ^= s << 25; s ^= s >> 27;
    return ((s * 2685821657736338717ULL) >> 11) * (1.0 / 9007199254740992.0);
}

double gaussian(uint64_t& s)
{
    double u1 = uniform(s);
    if(u1 < 1e-300) u1 = 1e-300;
    return std::sqrt(-2.0 * std::log(u1)) * std::cos(6.283185307179586 * uniform(s));
}

/* INP "@rate=10 k=10 noise=0.001": key=value words after the '@'. */
bool parseInp(const std::string& inp, SimChannel& ch, const std::string& recordName)
{
    std::string text = inp;
    const std::string::size_type at = text.find('@');
    if(at != std::string::npos)
        text = text.substr(at + 1);
    std::istringstream words(text);
    std::string word;
    while(words >> word)
    {
        const std::string::size_type eq = word.find('=');
        const std::string key = word.substr(0, eq);
        char* end = 0;
        const double v = eq == std::string::npos ? 0.0 : std::strtod(word.c_str() + eq + 1, &end);
        const bool number = eq != std::string::npos && end != 0 && *end == '\0' && end != word.c_str() + eq + 1;
        if(number && key == "rate" && v >= 1.0 && v <= 1000.0) ch.rate = v;
        else if(number && key == "k" && v > 0.0)               ch.k = v;
        else if(number && key == "noise" && v >= 0.0)          ch.noise = v;
        else
        {
            PVA_LOG(LogLevel::ERROR, "%s: bad INP word '%s' (rate=1..1000 k=>0 noise=>=0)",
                    recordName.c_str(), word.c_str());
            return false;
        }
    }
    return true;
}

/* The electronics: trigger, sample, ask the IOC to process the record. */
void acquisitionLoop(SimChannel* ch)
{
    const unsigned periodMs = static_cast<unsigned>(1000.0 / ch->rate + 0.5);
    uint64_t next = osal::monotonicMilliseconds();
    while(!ch->stop.load())
    {
        next += periodMs;
        const uint64_t now = osal::monotonicMilliseconds();
        if(next > now)
            osal::sleepMilliseconds(static_cast<unsigned>(next - now));
        else
            next = now;   // late: do not try to catch up

        Sample s;
        osal::getCurrentTime(s.time);
        for(int i = 0; i < 4; ++i)
            s.n[i] = gaussian(ch->seed);
        {
            osal::LockGuard guard(*ch->mutex);
            s.seq = ch->latest.seq + 1;
            ch->latest = s;
        }
        paras::scanIoRequest(&ch->scanList);
    }
}

} // namespace

void* DevBpmSim::createPrivateData(PVRecord& record)
{
    return new SimChannel(record.name);
}

void DevBpmSim::destroyPrivateData(void* data)
{
    SimChannel* ch = static_cast<SimChannel*>(data);
    if(ch == 0)
        return;
    ch->stop.store(true);
    if(ch->task)
    {
        ch->task->join();
        delete ch->task;
    }
    delete ch->mutex;
    delete ch;
}

long DevBpmSim::initRecord(PVRecord& record, void* privateData)
{
    SimChannel* ch = static_cast<SimChannel*>(privateData);
    if(ch == 0 || ch->mutex == 0 || !parseInp(record.deviceInput, *ch, record.name))
        return -1;
    /* A different noise sequence per record. */
    for(std::string::size_type i = 0; i < record.name.size(); ++i)
        ch->seed = (ch->seed ^ static_cast<unsigned char>(record.name[i])) * 1099511628211ULL;

    ch->task = osal::createTask([ch]() { acquisitionLoop(ch); }, "BpmSim", 0,
                                osal::kPriorityAcquisition);
    if(ch->task == 0 || !ch->task->start())
    {
        PVA_LOG(LogLevel::ERROR, "%s: cannot start the acquisition task", record.name.c_str());
        return -1;
    }
    PVA_LOG(LogLevel::INFO, "%s: simulated BPM electronics, %g Hz, k=%g mm, noise %g",
            record.name.c_str(), ch->rate, ch->k, ch->noise);
    return 0;
}

long DevBpmSim::getIoIntInfo(int cmd, PVRecord& record, void* privateData,
                             paras::IoScanList*& list)
{
    (void)cmd;
    (void)record;
    SimChannel* ch = static_cast<SimChannel*>(privateData);
    list = ch ? &ch->scanList : 0;
    return ch ? 0 : -1;
}

long DevBpmSim::read(PVRecord& record, void* privateData)
{
    SimChannel* ch = static_cast<SimChannel*>(privateData);
    if(ch == 0)
        return -1;
    Sample s;
    {
        osal::LockGuard guard(*ch->mutex);
        s = ch->latest;
    }
    if(s.seq == 0)
        return -1;   // no trigger yet: the record stays undefined

    ch->fault = paras::fieldNumber(record, "SIMF", 0.0) != 0.0;
    if(ch->fault)
        return 0;    // electronics silent: keep the last amplitudes, deviceAlarm() says why

    /* Beam: set position plus a slow orbit oscillation (0.5 Hz). */
    const double t = static_cast<double>(s.time.secondsPastEpoch % 1000) + s.time.nanoseconds * 1e-9;
    const double amp = paras::fieldNumber(record, "SIMA", 0.05);
    const double x = paras::fieldNumber(record, "SIMX", 0.0) + amp * std::sin(3.141592653589793 * t);
    const double y = paras::fieldNumber(record, "SIMY", 0.0) + amp * std::cos(3.141592653589793 * t);
    const double intensity = paras::fieldNumber(record, "SIMI", 40000.0);

    const double u = x / ch->k, v = y / ch->k, q = intensity / 4.0;
    const double button[4] = { q * (1 + u + v), q * (1 - u + v), q * (1 - u - v), q * (1 + u - v) };
    const char* const names[4] = { "A", "B", "C", "D" };
    for(int i = 0; i < 4; ++i)
    {
        double value = button[i] * (1.0 + ch->noise * s.n[i]);
        if(value < 0.0) value = 0.0;   // an ADC amplitude is never negative
        paras::setFieldNumber(record, names[i], std::floor(value + 0.5));   // whole counts
    }
    paras::setFieldNumber(record, "SEQ", static_cast<double>(s.seq));

    /* The trigger time, not the processing time (providesTimeStamp()). */
    record.value.setInt64("timeStamp.secondsPastEpoch", s.time.secondsPastEpoch);
    record.value.setInt32("timeStamp.nanoseconds", s.time.nanoseconds);
    return 0;
}

int DevBpmSim::deviceAlarm(void* privateData, const char*& status, std::string& message) const
{
    const SimChannel* ch = static_cast<const SimChannel*>(privateData);
    status = "COMM";
    if(ch && ch->fault)
    {
        message = "COMM: BPM electronics not responding (SIMF=1)";
        return 3;   // INVALID
    }
    return 0;      // with status set: clear our COMM alarm if it is still the record's
}
