// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file DevGateway.cpp
 * @brief How a gateway record works (read with DevGateway.h):
 *
 *   board IOC          PARAS client tasks              IOC scan task
 *   ---------          --------------------            -----------------------
 *   PV changes  --->   monitor callback:               record processes
 *                      store Data in Upstream          (SCAN "I/O Intr"):
 *                      under its mutex, then    --->   read()/write() copies
 *                      scanIoRequest()                 value, alarm, time and
 *                                                      metadata into the record
 *   put done    <---   put callback               <--- a client put: write()
 *                                                      sends it and waits
 *
 * The client tasks never touch the record (it may be locked by a scan);
 * they only fill Upstream. The record copies from Upstream when it
 * processes.
 */
/*
 * DevGateway.cpp
 *
 * "Gateway" device support: records that mirror PVs of other IOCs through
 * the PARAS client (see DevGateway.h, docs/GATEWAY.md).
 */
#include "DevGateway.h"

#include "Client/ParasClient.h"
#include "IoScan.h"
#include "PVRecord.h"
#include "RecordTimeStamp.h"
#include "PVALog.h"
#include "PARASRegistry.h"
#include "OSALMutex.h"
#include "OSALTask.h"
#include "OSALTime.h"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <sstream>
#include <vector>

namespace {

using paras::client::Data;
using paras::client::Value;

/**
 * @brief EPICS alarm conditions (menuAlarmStat): device alarms are reported by
 *        name, and the IOC keeps the pointer, so the names live here.
 */
const char* const kConditions[] = {
    "NO_ALARM", "READ", "WRITE", "HIHI", "HIGH", "LOLO", "LOW", "STATE", "COS", "COMM",
    "TIMEOUT", "HWLIMIT", "CALC", "SCAN", "LINK", "SOFT", "BAD_SUB", "UDF", "DISABLE",
    "SIMM", "READ_ACCESS", "WRITE_ACCESS"
};

/**
 * @brief The condition of an upstream alarm: its message up to ':' ("HIHI",
 *        "COMM: board lost"), as PARAS and EPICS servers send it; LINK when the
 *        message names none (the alarm still passes, with its text).
 */
const char* conditionOf(const std::string& message)
{
    const std::string::size_type colon = message.find(':');
    const std::string name = colon == std::string::npos ? message : message.substr(0, colon);
    for(std::size_t i = 1; i < sizeof kConditions / sizeof kConditions[0]; ++i)
        if(name == kConditions[i])
            return kConditions[i];
    return "LINK";
}

/* What the client tasks hand to the record: shared, so a late callback
 * never touches a record that is gone. */
/**
 * @brief Shared between the record and the client callbacks (shared_ptr).
 *
 * The callbacks hold a weak_ptr, so a callback that arrives late (after the
 * record is gone) finds nothing and returns. metaVersion: units, limits and
 * state strings rarely change, so they are copied into the record only when
 * this counter moved since the last copy.
 */
struct Upstream
{
    pva::osal::IMutex* mutex;
    paras::IoScanList scanList;
    bool connected = false;
    bool haveData = false;
    bool fresh = false;              ///< an update not yet copied into the record
    Data data;
    uint64_t metaVersion = 0;        ///< bumped on connect and on metadata changes
    std::string lastUnits;
    std::vector<std::string> lastChoices;
    uint64_t updates = 0;
    uint64_t connects = 0;

    /** @brief An upstream channel `name`, with its mutex and I/O Intr list. */
    explicit Upstream(const std::string& name) : mutex(pva::osal::createMutex()), scanList(name) {}
    /** @brief Frees the mutex. */
    ~Upstream() { delete mutex; }
};

/**
 * @brief The answer to one put, written by the client's callback and read by
 *        write(), which waits for it.
 *
 * Shared, so a reply arriving after write() gave up (timeout) writes into an
 * object that still exists.
 */
struct PutResult
{
    pva::osal::IMutex* mutex;
    bool done = false;
    paras::client::Status status;
    /** @brief An answer not yet received. */
    PutResult() : mutex(pva::osal::createMutex()) {}
    /** @brief Frees the mutex. */
    ~PutResult() { delete mutex; }
};

/**
 * @brief The private data of one gateway record.
 *
 * It starts INVALID/UDF: nothing is known about the upstream PV until the first
 * update.
 */
struct GatewayRecord
{
    std::string name;
    std::string pv;
    double timeoutSeconds = 5.0;
    std::shared_ptr<Upstream> upstream;
    std::shared_ptr<paras::client::Channel> channel;
    std::shared_ptr<paras::client::Subscription> subscription;
    uint64_t appliedMeta = 0;
    /** @brief Alarm of the last processing (deviceAlarm), as DevModbus. */
    int severity = 3;
    const char* status = "UDF";
    std::string message;
    const char* raised = 0;
    int raisedSeverity = 0;
    uint64_t puts = 0;
    uint64_t failedPuts = 0;
};

/**
 * @brief The message starts with the condition ("COMM: ...", as DevModbus): the
 *        IOC recognizes the alarm by it when the condition ends and clears it.
 */
void setAlarm(GatewayRecord& g, int severity, const char* status, const std::string& detail)
{
    g.severity = severity;
    g.status = severity > 0 ? status : 0;
    if(severity <= 0)
        g.message.clear();
    else if(detail.empty() || detail == status)
        g.message = status;
    else if(detail.compare(0, std::strlen(status), status) == 0 && detail.size() > std::strlen(status) &&
            detail[std::strlen(status)] == ':')
        g.message = detail;                       // an upstream "HIHI: ..." as it came
    else
        g.message = std::string(status) + ": " + detail;
}

/* ---- The client context: one for the whole gateway ---------------------- */

/** @brief The mutex around the client context. */
pva::osal::IMutex& contextMutex()
{
    static pva::osal::IMutex* m = pva::osal::createMutex();
    return *m;
}

paras::client::Context* g_context = 0;
std::vector<GatewayRecord*> g_records;      ///< for the report (records are never removed)

/**
 * @brief One client context for all records: one connection per board, shared
 *        by every record that mirrors a PV of that board.
 */
paras::client::Context& context()
{
    pva::osal::LockGuard lock(contextMutex());
    if(g_context == 0)
        g_context = new paras::client::Context();   // EPICS_PVA_*, EPICS_CA_* environment
    return *g_context;
}

/** @brief Every gateway record and its upstream state, for the report. */
std::string gatewayReport()
{
    std::ostringstream o;
    std::vector<GatewayRecord*> records;
    {
        pva::osal::LockGuard lock(contextMutex());
        records = g_records;
    }
    std::size_t up = 0;
    for(std::size_t i = 0; i < records.size(); ++i)
    {
        pva::osal::LockGuard lock(*records[i]->upstream->mutex);
        if(records[i]->upstream->connected)
            ++up;
    }
    o << "  " << records.size() << " gateway records, " << up << " upstream PVs connected\n";
    for(std::size_t i = 0; i < records.size(); ++i)
    {
        const GatewayRecord& g = *records[i];
        bool connected;
        uint64_t updates, connects;
        {
            pva::osal::LockGuard lock(*g.upstream->mutex);
            connected = g.upstream->connected;
            updates = g.upstream->updates;
            connects = g.upstream->connects;
        }
        if(connected && g.failedPuts == 0)
            continue;                          // only the ones that need a look
        o << "  " << g.name << " -> " << g.pv << "  " << (connected ? "connected" : "NOT connected")
          << "  updates " << updates << "  connects " << connects
          << "  puts " << g.puts << "  failed puts " << g.failedPuts << "\n";
    }
    return o.str();
}

typedef std::string (*ReportFunction)();
ReportFunction g_report = &gatewayReport;

/* ---- Copying upstream data into the record ------------------------------- */

/**
 * @brief Writes a number into a field of the record's pvAccess structure
 *        whatever its type (double or integer).
 *
 * NaN or infinity is not copied.
 */
bool setNumberNode(PVRecord& record, const std::string& path, double value)
{
    PVValue::Node* n = record.value.find(path);
    if(n == 0 || !std::isfinite(value))
        return false;
    switch(n->kind)
    {
    case PVValue::Kind::Float64: n->float64Value = value; return true;
    case PVValue::Kind::Int32: n->int32Value = static_cast<int32_t>(value); return true;
    case PVValue::Kind::Int64: n->int64Value = static_cast<int64_t>(value); return true;
    default: return false;
    }
}

/* Units, precision, limits and state strings from the upstream PV. With
 * pvAccess only the fields the upstream structure has; with CA (no
 * structure) the DBR_CTRL metadata, which always has them. */
/**
 * @brief So a GUI on the alias shows the board's units, precision and limits,
 *        and a bo/mbbo shows the board's state names, without the gateway
 *        database having to repeat them.
 */
void applyMetadata(PVRecord& record, const Data& d, bool enumRecord)
{
    const paras::client::Display& m = d.display;
    const bool ca = d.structure.empty();
    if(enumRecord)
    {
        PVValue::Node* c = record.value.find("value.choices");
        if(c != 0 && c->kind == PVValue::Kind::StringArray && !m.enumStrings.empty())
            c->stringArrayValue = m.enumStrings;
        return;
    }
    if(ca || d.structure.has("display.units"))
        record.value.setString("display.units", m.units);
    if((ca || d.structure.has("display.precision")) && m.precision >= 0)
        setNumberNode(record, "display.precision", m.precision);
    if(ca || d.structure.has("display.limitLow"))
    {
        setNumberNode(record, "display.limitLow", m.lowDisplay);
        setNumberNode(record, "display.limitHigh", m.highDisplay);
    }
    if(ca || d.structure.has("control.limitLow"))
    {
        setNumberNode(record, "control.limitLow", m.lowControl);
        setNumberNode(record, "control.limitHigh", m.highControl);
    }
}

/**
 * @brief The board's time stamp passes through (providesTimeStamp() is true):
 *        the time of the measurement, not of the copy.
 *
 * Only without one the gateway uses its own clock.
 */
void applyTime(PVRecord& record, const Data& d)
{
    pva::osal::TimeStamp t;
    if(d.time.secondsPastEpoch > 0)
    {
        t.secondsPastEpoch = d.time.secondsPastEpoch;
        t.nanoseconds = d.time.nanoseconds;
    }
    else
        pva::osal::getCurrentTime(t);
    paras::setRecordTimeStamp(record, t);
}

/**
 * @brief Copy the upstream alarm to the record (none when the upstream has
 *        none).
 */
void applyUpstreamAlarm(GatewayRecord& g, const Data& d)
{
    if(d.alarm.severity <= 0)
        setAlarm(g, 0, 0, std::string());
    else
        setAlarm(g, d.alarm.severity > 3 ? 3 : d.alarm.severity, conditionOf(d.alarm.message),
                 d.alarm.message);
}

/** @brief Stamp the record with the current time. */
void stampNow(PVRecord& record)
{
    pva::osal::TimeStamp t;
    if(pva::osal::getCurrentTime(t))
        paras::setRecordTimeStamp(record, t);
}

} // namespace

/* ---- Link ------------------------------------------------------------------ */

bool parseGatewayLink(const std::string& text, std::string& name, double& timeoutSeconds,
                      std::string& error)
{
    std::istringstream in(text);
    std::string word;
    name.clear();
    timeoutSeconds = 5.0;
    while(in >> word)
    {
        if(name.empty() && word[0] == '@')
            word.erase(0, 1);
        if(word.empty())
            continue;
        if(name.empty())
        {
            name = word;
            continue;
        }
        if(word.compare(0, 8, "timeout=") == 0)
        {
            char* end = 0;
            const double t = std::strtod(word.c_str() + 8, &end);
            if(end == word.c_str() + 8 || *end != '\0' || !(t > 0) || t > 3600)
            {
                error = "timeout= needs seconds (0 < t <= 3600): " + word;
                return false;
            }
            timeoutSeconds = t;
            continue;
        }
        error = "unknown option '" + word + "' (known: timeout=SECONDS)";
        return false;
    }
    if(name.empty())
    {
        error = "no upstream PV name";
        return false;
    }
    if(name.find("://") != std::string::npos && name.compare(0, 6, "pva://") != 0 &&
       name.compare(0, 5, "ca://") != 0)
    {
        error = "protocol must be pva:// or ca://: " + name;
        return false;
    }
    return true;
}

/* ---- Device support ---------------------------------------------------------- */

long DevGateway::init(int after)
{
    if(after == 0)
        PARASRegistry::instance().add("driver-report", "gateway", reinterpret_cast<void*>(&g_report));
    return 0;
}

void* DevGateway::createPrivateData(PVRecord& record)
{
    GatewayRecord* g = new GatewayRecord();
    g->name = record.name;
    g->upstream = std::make_shared<Upstream>(record.name);
    return g;
}

void DevGateway::destroyPrivateData(void* data)
{
    GatewayRecord* g = static_cast<GatewayRecord*>(data);
    if(g == 0)
        return;
    {
        pva::osal::LockGuard lock(contextMutex());
        for(std::size_t i = 0; i < g_records.size(); ++i)
            if(g_records[i] == g)
            {
                g_records.erase(g_records.begin() + static_cast<std::ptrdiff_t>(i));
                break;
            }
    }
    if(g->subscription)
        g->subscription->cancel();
    if(g->channel)
        g->channel->close();
    delete g;
}

/**
 * @brief Parse the link, then connect: a channel to the upstream PV and one
 *        monitor on it, for value, alarm and property (metadata) changes.
 *
 * Both callbacks only update Upstream and ask for the record to be processed.
 */
long DevGateway::initRecord(PVRecord& record, void* privateData)
{
    GatewayRecord& g = *static_cast<GatewayRecord*>(privateData);
    const std::string& text = isOutput() ? record.deviceOutput : record.deviceInput;
    std::string error;
    if(!parseGatewayLink(text, g.pv, g.timeoutSeconds, error))
    {
        PVA_LOG(LogLevel::ERROR, "Gateway %s: %s '%s': %s\n", record.name.c_str(),
                isOutput() ? "OUT" : "INP", text.c_str(), error.c_str());
        return -1;
    }
    if(kind_ == Waveform)
    {
        const PVValue::Node* v = record.value.find("value");
        if(v == 0 || v->kind != PVValue::Kind::DoubleArray)
        {
            PVA_LOG(LogLevel::ERROR, "Gateway %s: waveform needs FTVL \"DOUBLE\"\n", record.name.c_str());
            return -1;
        }
    }
    setAlarm(g, 3, "UDF", "no data from " + g.pv + " yet");

    std::shared_ptr<Upstream> up = g.upstream;
    std::weak_ptr<Upstream> weak = up;
    const bool enumRecord = kind_ == Bi || kind_ == Bo || kind_ == Mbbi || kind_ == Mbbo;
    g.channel = context().channel(g.pv);
    g.channel->onConnection([weak](bool connected)
    {
        std::shared_ptr<Upstream> u = weak.lock();
        if(!u)
            return;
        {
            pva::osal::LockGuard lock(*u->mutex);
            u->connected = connected;
            if(connected)
            {
                ++u->connects;
                ++u->metaVersion;      // new connection: metadata may differ
            }
        }
        if(!connected)
            paras::scanIoRequest(&u->scanList);   // INVALID/COMM at once
    });
    g.subscription = g.channel->monitor(
        paras::client::kEventValue | paras::client::kEventAlarm | paras::client::kEventProperty,
        [weak, enumRecord](const Data& d)
        {
            std::shared_ptr<Upstream> u = weak.lock();
            if(!u)
                return;
            {
                pva::osal::LockGuard lock(*u->mutex);
                const bool first = !u->haveData;
                u->data = d;
                u->haveData = true;
                u->fresh = true;
                ++u->updates;
                /* Metadata travels with every pvAccess update (the client
                 * keeps the whole structure): re-apply it only on change. */
                if(first || d.display.units != u->lastUnits ||
                   (enumRecord && d.display.enumStrings != u->lastChoices))
                {
                    u->lastUnits = d.display.units;
                    u->lastChoices = d.display.enumStrings;
                    ++u->metaVersion;
                }
            }
            paras::scanIoRequest(&u->scanList);
        });
    {
        pva::osal::LockGuard lock(contextMutex());
        g_records.push_back(&g);
    }
    PVA_LOG(LogLevel::INFO, "Gateway %s -> %s\n", record.name.c_str(), g.pv.c_str());
    return 0;
}

long DevGateway::getIoIntInfo(int cmd, PVRecord&, void* privateData, paras::IoScanList*& list)
{
    (void)cmd;
    GatewayRecord& g = *static_cast<GatewayRecord*>(privateData);
    list = &g.upstream->scanList;
    return 0;
}

bool DevGateway::asynchronous(void*) const
{
    return isOutput();
}

void DevGateway::setCompletion(void*, const std::function<void()>&)
{
    /* Never deferred (see the header). */
}

/* Copy the latest upstream reading into the record. False: nothing to copy
 * (the alarm says why). Called under the record lock. */
/**
 * @brief Take a copy of the latest upstream data under Upstream's mutex (a
 *        short lock), then work on the copy: the client task is never kept
 *        waiting by the record, nor the record by the client.
 */
static bool copyUpstream(DevGateway::Kind kind, PVRecord& record, GatewayRecord& g)
{
    Data d;
    bool connected, haveData;
    uint64_t meta;
    {
        pva::osal::LockGuard lock(*g.upstream->mutex);
        connected = g.upstream->connected;
        haveData = g.upstream->haveData;
        meta = g.upstream->metaVersion;
        if(connected && haveData)
            d = g.upstream->data;
        g.upstream->fresh = false;
    }
    if(!connected)
    {
        setAlarm(g, 3, "COMM", g.pv + " disconnected");
        return false;
    }
    if(!haveData)
    {
        setAlarm(g, 3, "UDF", "no data from " + g.pv + " yet");
        return false;
    }
    const bool enumRecord = kind == DevGateway::Bi || kind == DevGateway::Bo ||
                            kind == DevGateway::Mbbi || kind == DevGateway::Mbbo;
    if(meta != g.appliedMeta)
    {
        applyMetadata(record, d, enumRecord);
        g.appliedMeta = meta;
    }
    switch(kind)
    {
    case DevGateway::Ai:
    case DevGateway::Ao:
        record.value.setFloat64("value", d.value.toDouble());
        break;
    // A longin/longout holds a 32-bit integer: larger values are clamped.
    case DevGateway::Longin:
    case DevGateway::Longout:
    {
        const double v = d.value.toDouble();
        record.value.setInt32("value", v > 2147483647.0 ? 2147483647 : v < -2147483648.0
                                       ? static_cast<int32_t>(-2147483647 - 1) : static_cast<int32_t>(v));
        break;
    }
    case DevGateway::Bi:
    case DevGateway::Bo:
    case DevGateway::Mbbi:
    case DevGateway::Mbbo:
    {
        // bi/bo have two states (0, 1), mbbi/mbbo sixteen (0..15).
        const int maxIndex = (kind == DevGateway::Bi || kind == DevGateway::Bo) ? 1 : 15;
        const int index = static_cast<int>(d.value.toDouble());
        if(index < 0 || index > maxIndex)
        {
            setAlarm(g, 3, "STATE", g.pv + ": state " + std::to_string(index) + " out of range");
            return false;
        }
        record.value.setInt32("value.index", index);
        break;
    }
    case DevGateway::Waveform:
    {
        PVValue::Node* v = record.value.find("value");
        if(v == 0 || v->kind != PVValue::Kind::DoubleArray)
            return false;
        const std::vector<double>& n = d.value.numbers();
        const std::size_t count = record.maxArrayElements != 0 && n.size() > record.maxArrayElements
                                  ? record.maxArrayElements : n.size();
        v->doubleArrayValue.assign(n.begin(), n.begin() + static_cast<std::ptrdiff_t>(count));
        break;
    }
    }
    applyTime(record, d);
    applyUpstreamAlarm(g, d);
    return true;
}

long DevGateway::read(PVRecord& record, void* privateData)
{
    copyUpstream(kind_, record, *static_cast<GatewayRecord*>(privateData));
    return 0;    // value set by the device (no raw conversion); the alarm says the rest
}

/**
 * @brief An output record processes for two reasons, told apart by asyncPhase:
 *   AsyncStart  an upstream update (I/O Intr): copy it, write nothing
 *   otherwise   a client put: send the value upstream
 * The put is synchronous here: write() waits (polling every 1 ms) until
 * the board confirms, fails, or the timeout passes. The client that wrote
 * the alias thus gets success only when the board has processed the value.
 */
long DevGateway::write(PVRecord& record, void* privateData)
{
    GatewayRecord& g = *static_cast<GatewayRecord*>(privateData);
    if(record.asyncPhase == PVRecord::AsyncStart)
    {
        /* I/O Intr (or a scan): follow the upstream value; never write. */
        copyUpstream(kind_, record, g);
        return 0;
    }

    /* A put (or DOL / link write): send it upstream and wait for the board. */
    Value value;
    switch(kind_)
    {
    case Ao:
    {
        const PVValue::Node* v = record.value.find("value");
        value = Value(v != 0 && v->kind == PVValue::Kind::Float64 ? v->float64Value : 0.0);
        break;
    }
    case Longout:
    {
        const PVValue::Node* v = record.value.find("value");
        value = Value(v != 0 && v->kind == PVValue::Kind::Int32 ? v->int32Value : 0);
        break;
    }
    case Bo:
    case Mbbo:
    {
        const PVValue::Node* v = record.value.find("value.index");
        value = Value(v != 0 ? v->int32Value : 0);
        break;
    }
    default:
        return -1;
    }

    bool connected;
    {
        pva::osal::LockGuard lock(*g.upstream->mutex);
        connected = g.upstream->connected;
    }
    ++g.puts;
    if(!connected || !g.channel)
    {
        ++g.failedPuts;
        PVA_LOG(LogLevel::WARN, "Gateway %s: put refused, %s is disconnected\n",
                record.name.c_str(), g.pv.c_str());
        return -1;
    }
    std::shared_ptr<PutResult> result = std::make_shared<PutResult>();
    const bool sent = g.channel->put(value, [result](const paras::client::Status& s)
    {
        pva::osal::LockGuard lock(*result->mutex);
        result->status = s;
        result->done = true;
    });
    if(!sent)
    {
        ++g.failedPuts;
        PVA_LOG(LogLevel::WARN, "Gateway %s: put to %s not sent (disconnected)\n",
                record.name.c_str(), g.pv.c_str());
        return -1;
    }
    const uint64_t end = pva::osal::monotonicMilliseconds() +
                         static_cast<uint64_t>(g.timeoutSeconds * 1000.0);
    for(;;)
    {
        {
            pva::osal::LockGuard lock(*result->mutex);
            if(result->done)
                break;
        }
        if(pva::osal::monotonicMilliseconds() >= end)
        {
            ++g.failedPuts;
            PVA_LOG(LogLevel::WARN, "Gateway %s: put to %s not confirmed within %g s\n",
                    record.name.c_str(), g.pv.c_str(), g.timeoutSeconds);
            return -1;
        }
        pva::osal::sleepMilliseconds(1);
    }
    paras::client::Status s;
    {
        pva::osal::LockGuard lock(*result->mutex);
        s = result->status;
    }
    if(!s.ok)
    {
        ++g.failedPuts;
        PVA_LOG(LogLevel::WARN, "Gateway %s: put to %s failed: %s\n", record.name.c_str(),
                g.pv.c_str(), s.message.c_str());
        return -1;
    }
    stampNow(record);
    return 0;
}

int DevGateway::deviceAlarm(void* privateData, const char*& status, std::string& message) const
{
    GatewayRecord& g = *static_cast<GatewayRecord*>(privateData);
    if(g.severity <= 0)
    {
        status = g.raised;
        g.raised = 0;
        g.raisedSeverity = 0;
        return 0;
    }
    status = g.status;
    message = g.message;
    if(g.raised == 0 || g.severity > g.raisedSeverity)
    {
        g.raised = g.status;
        g.raisedSeverity = g.severity;
    }
    return g.severity;
}
