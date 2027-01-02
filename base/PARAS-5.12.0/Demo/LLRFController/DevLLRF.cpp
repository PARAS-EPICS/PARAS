// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file DevLLRF.cpp
 * @brief Device support DTYP "LLRF": see DevLLRF.h.
 *
 *   Context     one per controller (device name), shared by its records:
 *               the driver, the acquisition task, the newest frame and
 *               register snapshot, the three scan lists, the diagnostics
 *   LLRFRecord  one per record: what it reads or writes, and its alarm
 *
 * Only OSAL primitives are used, so this runs on every PARAS target.
 */
#include "DevLLRF.h"

#include "LLRFDriver.h"

#include "IoScan.h"
#include "paras_config.h"
#if PARAS_DEVICE_NDARRAY_LLRF
#include "NTNDArray.h"   // PVA-only: not in a CA-only image
#endif
#include "OSALAtomic.h"
#include "OSALEvent.h"
#include "OSALMutex.h"
#include "OSALTask.h"
#include "OSALTime.h"
#include "PVRecord.h"
#include "RecordFields.h"
#include "../../IOC/RecordTimeStamp.h"
#include "../../PVA/PVALog.h"
#include "../../RecordSupport/RecordConvert.h"
#include "../../Registry/PARASRegistry.h"

#include <cstring>
#include <map>
#include <sstream>
#include <vector>

using pva::osal::LockGuard;

namespace {

/* ---- Diagnostics ------------------------------------------------------- */

/**
 * @brief The diagnostic values a record may read (latencies, frame counters,
 *        settings).
 */
enum Diag
{
    DIAG_NONE, DIAG_LAT_IRQ_TASK, DIAG_LAT_IRQ_TASK_MAX, DIAG_LAT_SCAN, DIAG_LAT_SCAN_MAX,
    DIAG_LAT_WAVE, DIAG_LAT_WAVE_MAX, DIAG_LAT_HIST, DIAG_LAT_RESET, DIAG_FRAMES, DIAG_MISSED_IRQ,
    DIAG_WAVE_DIVIDER
};

const struct { const char* name; Diag diag; } kDiags[] = {
    { "LAT_IRQ_TASK", DIAG_LAT_IRQ_TASK }, { "LAT_IRQ_TASK_MAX", DIAG_LAT_IRQ_TASK_MAX },
    { "LAT_SCAN", DIAG_LAT_SCAN },         { "LAT_SCAN_MAX", DIAG_LAT_SCAN_MAX },
    { "LAT_WAVE", DIAG_LAT_WAVE },         { "LAT_WAVE_MAX", DIAG_LAT_WAVE_MAX },
    { "LAT_HIST", DIAG_LAT_HIST },         { "LAT_RESET", DIAG_LAT_RESET },
    { "FRAMES", DIAG_FRAMES },             { "MISSED_IRQ", DIAG_MISSED_IRQ },
    { "WAVE_DIVIDER", DIAG_WAVE_DIVIDER },
};

const unsigned kHistBins = 50;
const unsigned kHistBinMicros = 100;
const unsigned kStatusDivider = 10;

/** @brief Latency in us of one stage: the newest and the largest. */
struct Latency
{
    uint32_t last = 0;
    uint32_t max = 0;
    /** @brief Record one latency in microseconds (last and maximum). */
    void add(uint32_t us)
    {
        last = us;
        if(us > max)
            max = us;
    }
};

/* ---- Shared context (one per controller) ---------------------------- */

/**
 * @brief One LLRF controller: its driver, the latest frame and the statistics,
 *        shared by every record on it.
 */
struct Context
{
    std::string device;
    llrf::Driver* driver = 0;

    /**
     * @brief Written by the interrupt handler, read by the acquisition task:
     *        32-bit atomics, the widest that are lock-free on a 32-bit target
     *        (OSALAtomic.h).
     *
     * The time wraps every 71 minutes; differences stay right.
     */
    pva::osal::Atomic<uint32_t> irqSequence;
    pva::osal::Atomic<uint32_t> irqMicros;
    pva::osal::IEvent* irqEvent = pva::osal::createEvent();
    pva::osal::ITask* task = 0;

    paras::IoScanList acq{"llrf acq"};
    paras::IoScanList wave{"llrf wave"};
    paras::IoScanList status{"llrf status"};

    /**
     * @brief mutex_ guards everything below (the acquisition task writes, the
     *        records read).
     */
    pva::osal::IMutex* mutex = pva::osal::createMutex();
    llrf::Frame* frame = new llrf::Frame();    ///< newest frame, as the records see it
    llrf::Frame* scratch = new llrf::Frame();  ///< the task copies into this, then swaps
    bool haveFrame = false;
    int32_t regs[llrf::REG_COUNT] = {};
    pva::osal::TimeStamp frameTime = {0, 0};
    uint64_t frames = 0;
    uint64_t missedIrq = 0;
    uint32_t waveDivider = 10;
    Latency irqToTask, irqToScan, irqToWave;
    uint64_t scanMeasuredSeq = 0, waveMeasuredSeq = 0;
    uint32_t hist[kHistBins] = {};
};

/** @brief The controllers by device name. */
std::map<std::string, Context*>& contexts()
{
    static std::map<std::string, Context*> m;
    return m;
}

/** @brief The mutex around contexts(). */
pva::osal::IMutex* contextsMutex()
{
    static pva::osal::IMutex* m = pva::osal::createMutex();
    return m;
}

/**
 * @brief The frame interrupt (ISR context on an RTOS): two lock-free stores and
 *        an ISR-safe signal.
 *
 * No copying, no allocation, no mutex, no record.
 */
void onInterrupt(void* arg, uint64_t sequence, uint64_t irqMicros)
{
    Context* c = static_cast<Context*>(arg);
    c->irqSequence.store(static_cast<uint32_t>(sequence));
    c->irqMicros.store(static_cast<uint32_t>(irqMicros));
    c->irqEvent->signalFromIsr();
}

/** @brief Monotonic microseconds, 32 bits. */
uint32_t nowMicros32()
{
    return static_cast<uint32_t>(pva::osal::monotonicMicroseconds());
}

/**
 * @brief The acquisition task: the interrupt's "bottom half".
 *
 * Copies the frame and the readback registers once for all records, works out
 * the frame's wall-clock time, then requests the scan lists. It never processes
 * a record: the IOC's I/O-scan tasks do, at their own priority.
 */
void acquisitionLoop(Context* c)
{
    uint32_t lastSeq = 0;
    for(;;)
    {
        c->irqEvent->wait();
        const uint32_t woke = nowMicros32();
        const uint32_t irqUs = c->irqMicros.load();
        const uint32_t seq = c->irqSequence.load();

        if(!c->driver->latestFrame(*c->scratch))
            continue;
        int32_t regs[llrf::REG_COUNT] = {};
        for(int r = 1; r < llrf::REG_COUNT; ++r)
            c->driver->readRegister(static_cast<llrf::Register>(r), regs[r]);

        /* Wall-clock time of the interrupt: now, minus how long ago it was. */
        pva::osal::TimeStamp t;
        const bool haveTime = pva::osal::getCurrentTime(t);
        if(haveTime)
        {
            const uint32_t ago = nowMicros32() - static_cast<uint32_t>(c->scratch->irqMicros);
            int64_t ns = static_cast<int64_t>(t.nanoseconds) - static_cast<int64_t>(ago) * 1000;
            int64_t s = t.secondsPastEpoch;
            while(ns < 0) { ns += 1000000000; --s; }
            t.secondsPastEpoch = s;
            t.nanoseconds = static_cast<int32_t>(ns);
        }

        uint64_t frames;
        uint32_t waveDivider;
        {
            LockGuard g(*c->mutex);
            llrf::Frame* f = c->frame;
            c->frame = c->scratch;
            c->scratch = f;
            std::memcpy(c->regs, regs, sizeof regs);
            if(haveTime)
                c->frameTime = t;
            if(c->haveFrame && seq != lastSeq + 1)
                c->missedIrq += static_cast<uint32_t>(seq - lastSeq - 1);
            c->haveFrame = true;
            c->irqToTask.add(woke - irqUs);
            frames = ++c->frames;
            waveDivider = c->waveDivider;
        }
        lastSeq = seq;

        paras::scanIoRequest(&c->acq);
        if(waveDivider != 0 && frames % waveDivider == 0)
            paras::scanIoRequest(&c->wave);
        if(frames % kStatusDivider == 0)
            paras::scanIoRequest(&c->status);
    }
}

/** @brief The controller's context, created (driver started) on first use. */
Context* contextFor(const std::string& device, std::string& error)
{
    LockGuard g(*contextsMutex());
    std::map<std::string, Context*>::iterator it = contexts().find(device);
    if(it != contexts().end())
        return it->second;
    llrf::Driver* driver = llrf::createDriver(device, error);
    if(driver == 0)
        return 0;
    Context* c = new Context();
    c->device = device;
    c->driver = driver;
    driver->setInterruptHandler(&onInterrupt, c);
    c->task = pva::osal::createTask([c]() { acquisitionLoop(c); }, "LLRFAcq", 0,
                                    pva::osal::kPriorityAcquisition);
    if(c->task == 0 || !c->task->startDetached() || !driver->start(error))
    {
        if(error.empty())
            error = "cannot start the acquisition task";
        return 0;   // kept alive: the detached task may already run
    }
    contexts()[device] = c;
    PVA_LOG(LogLevel::INFO, "LLRF %s: %s, %u frames/s", device.c_str(), driver->description(), llrf::kFrameHz);
    return c;
}

/** @brief "dbior llrf". */
std::string llrfReport()
{
    std::ostringstream o;
    LockGuard g(*contextsMutex());
    if(contexts().empty())
        o << "  no LLRF controllers (no record uses DTYP \"LLRF\")\n";
    for(std::map<std::string, Context*>::iterator it = contexts().begin(); it != contexts().end(); ++it)
    {
        Context& c = *it->second;
        LockGuard l(*c.mutex);
        o << "  " << c.device << ": " << c.driver->description() << "\n"
          << "    frames " << c.frames << "  missed interrupts " << c.missedIrq
          << "  buffer overruns " << c.regs[llrf::REG_BUFFER_OVERRUNS] << "  waveforms every "
          << c.waveDivider << " frames\n"
          << "    latency (us) irq->task " << c.irqToTask.last << " (max " << c.irqToTask.max << ")"
          << "  irq->records " << c.irqToScan.last << " (max " << c.irqToScan.max << ")"
          << "  irq->waveforms " << c.irqToWave.last << " (max " << c.irqToWave.max << ")\n";
    }
    return o.str();
}

typedef std::string (*ReportFunction)();
ReportFunction g_report = &llrfReport;

/* ---- Per record --------------------------------------------------------- */

/**
 * @brief Which I/O Intr list a record joins: per frame, per waveform update or
 *        per status change.
 */
enum Group { GROUP_NONE, GROUP_ACQ, GROUP_WAVE, GROUP_STATUS };

/**
 * @brief Per-record data of DTYP "LLRF": controller, target (register, waveform
 *        or diagnostic), group and alarm.
 */
struct LLRFRecord
{
    Context* ctx = 0;
    /** @brief What the record reads or writes. */
    enum Target { REG, WAVE, DIAG } target = REG;
    llrf::Register reg = llrf::REG_COUNT;
    llrf::Channel channel = llrf::CH_PICKUP;
    Diag diag = DIAG_NONE;
    Group group = GROUP_NONE;
    std::vector<int16_t> samples;      ///< ndarray/waveform: this record's copy
    /**
     * @brief Alarm of the last processing, and the one on the record (to
     *        clear).
     */
    int severity = 3;
    const char* status = "UDF";
    std::string message = "UDF: no frame yet";
    const char* raised = 0;
    int raisedSeverity = 0;
};

/** @brief Set the record's alarm (message: status and detail). */
void setAlarm(LLRFRecord& m, int severity, const char* status, const std::string& detail)
{
    m.severity = severity;
    m.status = status;
    m.message = status == 0 ? std::string() : std::string(status) + (detail.empty() ? "" : ": " + detail);
}

/**
 * @brief The link: "@\<device> reg=\<register>" (or wave=\<channel>,
 *        diag=\<name>) and options such as group=; the device picks the driver
 *        (createDriver).
 */
bool parseLink(const std::string& link, std::string& device, LLRFRecord& m, std::string& error)
{
    std::istringstream in(link);
    std::string word;
    in >> device;
    if(!device.empty() && device[0] == '@')
        device.erase(0, 1);
    if(device.empty())
    {
        error = "no device in the link";
        return false;
    }
    bool what = false;
    while(in >> word)
    {
        const std::size_t eq = word.find('=');
        const std::string key = eq == std::string::npos ? word : word.substr(0, eq);
        const std::string value = eq == std::string::npos ? std::string() : word.substr(eq + 1);
        if(key == "reg")
        {
            m.target = LLRFRecord::REG;
            if(!llrf::registerFromName(value, m.reg))
            {
                error = "unknown register '" + value + "'";
                return false;
            }
            what = true;
        }
        else if(key == "wave")
        {
            m.target = LLRFRecord::WAVE;
            if(!llrf::channelFromName(value, m.channel))
            {
                error = "unknown channel '" + value + "' (pickup, forward, reflected, reference)";
                return false;
            }
            what = true;
        }
        else if(key == "diag")
        {
            m.target = LLRFRecord::DIAG;
            for(std::size_t k = 0; k < sizeof kDiags / sizeof kDiags[0]; ++k)
                if(value == kDiags[k].name)
                    m.diag = kDiags[k].diag;
            if(m.diag == DIAG_NONE)
            {
                error = "unknown diagnostic '" + value + "'";
                return false;
            }
            what = true;
        }
        else if(key == "group")
        {
            m.group = value == "acq" ? GROUP_ACQ : value == "wave" ? GROUP_WAVE
                    : value == "status" ? GROUP_STATUS : GROUP_NONE;
            if(m.group == GROUP_NONE)
            {
                error = "unknown group '" + value + "' (acq, wave, status)";
                return false;
            }
        }
        else
        {
            error = "unknown link word '" + word + "'";
            return false;
        }
    }
    if(!what)
    {
        error = "the link needs reg=, wave= or diag=";
        return false;
    }
    return true;
}

/** @brief A diagnostic's value (under the context mutex). */
uint64_t diagValue(const Context& c, Diag d)
{
    switch(d)
    {
    case DIAG_LAT_IRQ_TASK: return c.irqToTask.last;
    case DIAG_LAT_IRQ_TASK_MAX: return c.irqToTask.max;
    case DIAG_LAT_SCAN: return c.irqToScan.last;
    case DIAG_LAT_SCAN_MAX: return c.irqToScan.max;
    case DIAG_LAT_WAVE: return c.irqToWave.last;
    case DIAG_LAT_WAVE_MAX: return c.irqToWave.max;
    case DIAG_FRAMES: return c.frames;
    case DIAG_MISSED_IRQ: return c.missedIrq;
    case DIAG_WAVE_DIVIDER: return c.waveDivider;
    default: return 0;
    }
}

/**
 * @brief Measure "interrupt -> this record processed" for the frame being read
 *        (under the context mutex).
 */
void measure(Context& c, const LLRFRecord& m)
{
    const uint32_t lat = nowMicros32() - static_cast<uint32_t>(c.frame->irqMicros);
    if(m.group == GROUP_ACQ && c.scanMeasuredSeq != c.frame->sequence)
    {
        c.scanMeasuredSeq = c.frame->sequence;     // the frame's first acq record
        c.irqToScan.add(lat);
        const uint32_t bin = lat / kHistBinMicros;
        ++c.hist[bin < kHistBins ? bin : kHistBins - 1];
    }
    else if(m.group == GROUP_WAVE)
    {
        if(c.waveMeasuredSeq != c.frame->sequence)
        {
            c.waveMeasuredSeq = c.frame->sequence;
            c.irqToWave.last = 0;
        }
        if(lat > c.irqToWave.last)                  // ends as the frame's last wave record
            c.irqToWave.add(lat);
    }
}

} // namespace

/* ---- Device support entry points ------------------------------------ */

/** @brief init(0): register the LLRF report with the driver-report table. */
long DevLLRF::init(int after)
{
    if(after == 0)
        PARASRegistry::instance().add("driver-report", "llrf", reinterpret_cast<void*>(&g_report));
    return 0;
}

/** @brief A new LLRFRecord. */
void* DevLLRF::createPrivateData(PVRecord& record)
{
    (void)record;
    return new LLRFRecord();
}

/** @brief Frees the LLRFRecord. */
void DevLLRF::destroyPrivateData(void* data)
{
    delete static_cast<LLRFRecord*>(data);
}

/**
 * @brief Connect the record to its target.
 *
 * Outputs start from the controller's current value (bumpless) and are then
 * defined: not UDF, stamped now.
 */
long DevLLRF::initRecord(PVRecord& record, void* privateData)
{
    LLRFRecord& m = *static_cast<LLRFRecord*>(privateData);
    const std::string& link = isOutput() ? record.deviceOutput : record.deviceInput;
    std::string device, error;
    if(!parseLink(link, device, m, error) || (m.ctx = contextFor(device, error)) == 0)
    {
        PVA_LOG(LogLevel::ERROR, "LLRF %s: link '%s': %s", record.name.c_str(), link.c_str(), error.c_str());
        return -1;
    }

    /* What this record type can do with its target. */
    const bool arrayRecord = kind_ == Waveform || kind_ == NDArray;
    if(arrayRecord != (m.target == LLRFRecord::WAVE || m.diag == DIAG_LAT_HIST) ||
       (isOutput() && m.target == LLRFRecord::REG && !llrf::registerWritable(m.reg)) ||
       (isOutput() && m.target == LLRFRecord::DIAG && m.diag != DIAG_WAVE_DIVIDER && m.diag != DIAG_LAT_RESET) ||
       (kind_ == NDArray && m.target != LLRFRecord::WAVE))
    {
        PVA_LOG(LogLevel::ERROR, "LLRF %s: '%s' cannot be used by this record type", record.name.c_str(), link.c_str());
        return -1;
    }
    if(kind_ == NDArray)
    {
        std::map<std::string, std::string>::const_iterator f = record.fields.find("FTVL");
        if(f == record.fields.end() || f->second != "SHORT")
        {
            PVA_LOG(LogLevel::ERROR, "LLRF %s: the samples are signed 16-bit: set FTVL \"SHORT\"", record.name.c_str());
            return -1;
        }
    }

    /* Outputs start from the controller's value (bumpless). */
    if(isOutput() && m.target == LLRFRecord::REG && m.reg != llrf::REG_FAULT_RESET)
    {
        int32_t raw = 0;
        if(m.ctx->driver->readRegister(m.reg, raw))
        {
            if(kind_ == Ao)
            {
                paras::setFieldNumber(record, "RVAL", raw);
                record.value.setFloat64("value", paras::rawToEngineering(record, raw));
            }
            else if(kind_ == Bo)
                record.value.setInt32("value.index", raw != 0);
            else
                record.value.setInt32("value", raw);
            setAlarm(m, 0, 0, std::string());
            /* Defined from the controller: not UDF, stamped now. */
            record.value.setInt32("alarm.severity", 0);
            record.value.setInt32("alarm.status", 0);
            record.value.setString("alarm.message", "NO_ALARM");
            pva::osal::TimeStamp now;
            if(pva::osal::getCurrentTime(now))
                paras::setRecordTimeStamp(record, now);
        }
    }
    return 0;
}

/**
 * @brief SCAN "I/O Intr": the list of the record's group.
 *
 * @return -1 for a record with no group
 */
long DevLLRF::getIoIntInfo(int cmd, PVRecord& record, void* privateData, paras::IoScanList*& list)
{
    (void)cmd;
    LLRFRecord& m = *static_cast<LLRFRecord*>(privateData);
    if(m.ctx == 0 || m.group == GROUP_NONE)
    {
        PVA_LOG(LogLevel::ERROR, "LLRF %s: SCAN \"I/O Intr\" needs group=acq, wave or status in the link",
                record.name.c_str());
        return -1;
    }
    list = m.group == GROUP_ACQ ? &m.ctx->acq : m.group == GROUP_WAVE ? &m.ctx->wave : &m.ctx->status;
    return 0;
}

/**
 * @brief I/O Intr records read the register snapshot of the frame that
 *        triggered them; a passive record reads the live value.
 *
 * Returns "raw read" so the record applies LINR/ESLO/EOFF.
 */
long DevLLRF::read(PVRecord& record, void* privateData)
{
    LLRFRecord& m = *static_cast<LLRFRecord*>(privateData);
    Context& c = *m.ctx;
    pva::osal::TimeStamp stamp = {0, 0};
    bool frameStamp = false;
    long rc = 0;
    int32_t raw = 0;
    uint64_t diag = 0;
    uint64_t sequence = 0;
    bool liveRead = false;

    {
        LockGuard g(*c.mutex);
        if(m.target != LLRFRecord::DIAG && m.group != GROUP_NONE && !c.haveFrame)
        {
            setAlarm(m, 3, "UDF", "no frame yet");
            return 0;
        }
        if(m.group != GROUP_NONE && c.haveFrame)
        {
            measure(c, m);
            stamp = c.frameTime;
            frameStamp = true;
            sequence = c.frame->sequence;
        }
        if(m.target == LLRFRecord::WAVE)
            m.samples.assign(c.frame->samples[m.channel], c.frame->samples[m.channel] + llrf::kSamples);
        else if(m.target == LLRFRecord::DIAG && m.diag == DIAG_LAT_HIST)
            m.samples.clear();
        else if(m.target == LLRFRecord::DIAG)
            diag = diagValue(c, m.diag);
        else if(m.group != GROUP_NONE)
            raw = c.regs[m.reg];               // the frame's register snapshot
        else
            liveRead = true;                   // a passive record reads now
        if(m.diag == DIAG_LAT_HIST)
        {
            PVValue::Node* v = record.value.find("value");
            if(v != 0 && v->kind == PVValue::Kind::DoubleArray)
                v->doubleArrayValue.assign(c.hist, c.hist + kHistBins);
        }
    }
    if(liveRead && !c.driver->readRegister(m.reg, raw))
    {
        setAlarm(m, 3, "COMM", "register read failed");
        return 0;
    }

    switch(kind_)
    {
    case Ai:
        paras::setFieldNumber(record, "RVAL", raw);
        rc = kDeviceReadRaw;                   // the record applies LINR/ESLO
        break;
    case Bi:
        paras::setFieldNumber(record, "RVAL", raw);
        record.value.setInt32("value.index", raw != 0);
        break;
    case Longin:
        record.value.setInt32("value", m.target == LLRFRecord::DIAG
                                           ? static_cast<int32_t>(diag > 0x7FFFFFFF ? 0x7FFFFFFF : diag)
                                           : raw);
        break;
    case Waveform:
        if(m.target == LLRFRecord::WAVE)
        {
            PVValue::Node* v = record.value.find("value");
            if(v == 0 || v->kind != PVValue::Kind::DoubleArray)
            {
                setAlarm(m, 3, "READ", "waveform needs FTVL \"DOUBLE\"");
                return 0;
            }
            v->doubleArrayValue.assign(m.samples.begin(), m.samples.end());
        }
        break;
#if PARAS_DEVICE_NDARRAY_LLRF
    case NDArray:
    {
        ntndarray::Frame f;
        if(!ntndarray::elementFromFtvl("SHORT", f.elementCode))
            return -1;
        f.data = m.samples.data();
        f.bytes = m.samples.size() * sizeof(int16_t);
        f.dims.push_back(static_cast<int32_t>(m.samples.size()));
        f.uniqueId = static_cast<int32_t>(sequence & 0x7FFFFFFF);
        f.secondsPastEpoch = stamp.secondsPastEpoch;
        f.nanoseconds = stamp.nanoseconds;
        if(!ntndarray::setFrame(record.value, f))
        {
            setAlarm(m, 3, "READ", "cannot publish the frame");
            return 0;
        }
        break;
    }
#endif
    default:
        break;
    }

    if(!frameStamp)
        pva::osal::getCurrentTime(stamp);
    paras::setRecordTimeStamp(record, stamp);
    setAlarm(m, 0, 0, std::string());
    return rc;
}

/** @brief Write RVAL (VAL already converted by the record) to the register. */
long DevLLRF::write(PVRecord& record, void* privateData)
{
    LLRFRecord& m = *static_cast<LLRFRecord*>(privateData);
    Context& c = *m.ctx;
    if(m.target == LLRFRecord::DIAG)
    {
        LockGuard g(*c.mutex);
        if(m.diag == DIAG_WAVE_DIVIDER)
        {
            const double n = paras::fieldNumber(record, "VAL", 0);
            PVValue::Node* v = record.value.find("value");
            const int32_t value = v != 0 && v->kind == PVValue::Kind::Int32 ? v->int32Value : static_cast<int32_t>(n);
            c.waveDivider = value < 1 ? 1 : static_cast<uint32_t>(value);
        }
        else if(m.diag == DIAG_LAT_RESET)
        {
            c.irqToTask.max = c.irqToScan.max = c.irqToWave.max = 0;
            std::memset(c.hist, 0, sizeof c.hist);
        }
    }
    else
    {
        int32_t raw = 0;
        PVValue::Node* v = record.value.find(kind_ == Bo ? "value.index" : "value");
        if(kind_ == Ao)
            raw = static_cast<int32_t>(paras::fieldNumber(record, "RVAL", 0));   // VAL converted by the record
        else if(v != 0 && v->kind == PVValue::Kind::Int32)
            raw = v->int32Value;
        if(!c.driver->writeRegister(m.reg, raw))
        {
            setAlarm(m, 3, "WRITE", std::string("cannot write ") + llrf::registerName(m.reg));
            return 0;
        }
    }
    pva::osal::TimeStamp now;
    if(pva::osal::getCurrentTime(now))
        paras::setRecordTimeStamp(record, now);
    setAlarm(m, 0, 0, std::string());
    return 0;
}

/**
 * @brief The IOC keeps the alarm already on the record unless the new one is
 *        more severe (maximize severity): remember which one is on it, to clear
 *        it.
 */
int DevLLRF::deviceAlarm(void* privateData, const char*& status, std::string& message) const
{
    LLRFRecord& m = *static_cast<LLRFRecord*>(privateData);
    if(m.severity <= 0)
    {
        status = m.raised;
        m.raised = 0;
        m.raisedSeverity = 0;
        return 0;
    }
    status = m.status;
    message = m.message;
    if(m.raised == 0 || m.severity > m.raisedSeverity)
    {
        m.raised = m.status;
        m.raisedSeverity = m.severity;
    }
    return m.severity;
}
