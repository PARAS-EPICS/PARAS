// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file DevBpmSim.cpp
 * @brief "BPM Sim": simulated BPM electronics for the bpm record.
 *
 * Read this file as a model for real interrupt-driven hardware:
 *
 *   acquisition task (one per record)        IOC scan task
 *   ---------------------------------        ------------------------------
 *   wait for the next trigger
 *   take a sample, time-stamp it
 *   store it under the mutex     ------>      (sample waits in SimChannel)
 *   scanIoRequest(&scanList)     ------>      process the record:
 *                                               read() copies the sample
 *                                               under the mutex and fills
 *                                               A, B, C, D; the record
 *                                               support computes X and Y
 *
 * The acquisition task never touches the record; the scan task never waits
 * for the hardware. The mutex makes the hand-over of one Sample safe.
 */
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

/**
 * @brief The OSAL (operating-system abstraction layer) gives tasks, mutexes,
 *        time and atomics with one API on Linux, FreeRTOS, uC/OS-III, RTEMS and
 *        Zephyr, so this file builds unchanged for every board.
 */
namespace osal = pva::osal;

namespace
{

/**
 * @brief One sample of the electronics: its sequence number, trigger time and
 *        the noise of the four channels (standard normal).
 */
struct Sample
{
    /** @brief An empty sample. */
    Sample() : seq(0) { n[0] = n[1] = n[2] = n[3] = 0.0; }
    uint64_t seq;
    osal::TimeStamp time;
    double n[4];
};

/* Per-record state. */
/**
 * @brief Everything one bpm record needs from its electronics.
 *
 * It is the record's "private data": createPrivateData() makes it, the IOC
 * passes it back to every call for that record.
 */
struct SimChannel
{
    /**
     * @brief A channel `name`: 10 Hz, gain 10, noise 0.001, no fault; its task
     *        starts at initRecord.
     */
    explicit SimChannel(const std::string& name)
        : scanList(name), mutex(osal::createMutex()), task(0), stop(false),
          rate(10.0), k(10.0), noise(0.001), seed(0x2545F4914F6CDD1DULL), fault(false) {}
    paras::IoScanList scanList;   ///< one acquisition clock -> one scan list
    osal::IMutex* mutex;          ///< protects latest
    osal::ITask* task;
    osal::Atomic<bool> stop;
    double rate, k, noise;
    uint64_t seed;
    Sample latest;
    bool fault;                   ///< last read() saw SIMF=1 (read under the record lock)
};

/* xorshift64* and Box-Muller: portable, no <random> state per platform. */
/**
 * @brief Pseudo-random numbers for the noise.
 *
 * A small generator of our own gives the same behaviour on every platform (some
 * RTOS C libraries have no \<random>). uniform() returns a number in [0, 1).
 */
double uniform(uint64_t& s)
{
    s ^= s >> 12; s ^= s << 25; s ^= s >> 27;
    return ((s * 2685821657736338717ULL) >> 11) * (1.0 / 9007199254740992.0);
}

/**
 * @brief Box-Muller transform: two uniform numbers give one number from a
 *        normal (Gaussian) distribution with mean 0 and standard deviation 1,
 *        the usual model for electronic noise.
 */
double gaussian(uint64_t& s)
{
    double u1 = uniform(s);
    if(u1 < 1e-300) u1 = 1e-300;
    return std::sqrt(-2.0 * std::log(u1)) * std::cos(6.283185307179586 * uniform(s));
}

/* INP "@rate=10 k=10 noise=0.001": key=value words after the '@'. */
/**
 * @brief For an INP that is not a link, EPICS convention is that
 *        device-specific text follows '@'.
 *
 * Each word must be key=value with a valid number in range; anything else is an
 * error, so a typo in the .db is found at start-up instead of silently using a
 * default.
 */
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
/**
 * @brief The body of the acquisition task.
 *
 * "next" is the time of the next trigger on a fixed grid, so small delays do
 * not accumulate into drift. If the task fell behind (the system was busy) it
 * restarts the grid from now rather than sending a burst of samples to catch
 * up.
 */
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
            // LockGuard locks the mutex here and unlocks it at the closing brace
            // (RAII), so the lock is held only while the Sample is copied.
            osal::LockGuard guard(*ch->mutex);
            s.seq = ch->latest.seq + 1;
            ch->latest = s;
        }
        // Ask the IOC to process every record on this scan list. It returns at
        // once; the processing happens later on the IOC's I/O scan task. Requests
        // that arrive before the scan task gets to them are merged into one.
        paras::scanIoRequest(&ch->scanList);
    }
}

} // namespace

void* DevBpmSim::createPrivateData(PVRecord& record)
{
    return new SimChannel(record.name);
}

/**
 * @brief Stop the task before freeing what it uses: set stop, then join() waits
 *        for the loop to see it and return.
 */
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

    // kPriorityAcquisition: above the IOC's scan tasks, so the trigger timing
    // is not disturbed by record processing. The lambda captures ch, the
    // record's private data, and runs the loop in the new task.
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

/**
 * @brief Called for SCAN "I/O Intr" records when they are added to (cmd 0) or
 *        removed from (cmd 1) I/O scanning: we hand back the scan list that
 *        scanIoRequest() will trigger.
 *
 * One list per record here, because each record has its own electronics; one
 * list per board is common too.
 */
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

    // read() runs with the record locked, so reading its fields here is safe.
    ch->fault = paras::fieldNumber(record, "SIMF", 0.0) != 0.0;
    if(ch->fault)
        return 0;    // electronics silent: keep the last amplitudes, deviceAlarm() says why

    /* Beam: set position plus a slow orbit oscillation (0.5 Hz). */
    // The oscillation is a function of the trigger time, so all samples agree
    // with their time stamps. The "% 1000" keeps the number small enough for
    // double precision.
    const double t = static_cast<double>(s.time.secondsPastEpoch % 1000) + s.time.nanoseconds * 1e-9;
    const double amp = paras::fieldNumber(record, "SIMA", 0.05);
    const double x = paras::fieldNumber(record, "SIMX", 0.0) + amp * std::sin(3.141592653589793 * t);
    const double y = paras::fieldNumber(record, "SIMY", 0.0) + amp * std::cos(3.141592653589793 * t);
    const double intensity = paras::fieldNumber(record, "SIMI", 40000.0);

    // The inverse of the record's difference over sum: share the intensity over
    // the four buttons so that (A + D) - (B + C), divided by the sum, is x / k.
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

/**
 * @brief After process(), the IOC asks the device support for its own alarm and
 *        combines it with the record's alarm, the most severe winning.
 *
 * Returning a severity with status "COMM" makes CA show STAT COMM; returning 0
 * with the same status clears an alarm this device raised earlier.
 */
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
