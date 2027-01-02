// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file SeqClientBackend.cpp
 * @brief SeqClientBackend.cpp: the engine's PVs through the PARAS client
 *        (SeqClientBackend.h).
 */
#include "SeqClientBackend.h"

#include "Client/ParasClient.h"
#include "OSALMutex.h"

#include <cstdlib>
#include <sstream>

namespace pseq {

using paras::client::Data;
using paras::client::Value;
using pva::osal::LockGuard;

namespace {

/**
 * @brief A function-local static is created the first time the function runs.
 *
 * The mutex makes sure two machines starting at once do not both create a
 * client context.
 */
pva::osal::IMutex& contextMutex()
{
    static pva::osal::IMutex* m = pva::osal::createMutex();
    return *m;
}

} // namespace

/**
 * @brief One client context for the whole IOC: it owns the network sockets and
 *        the client's tasks, and searches for every PV of every machine.
 *
 * It is never deleted: it must outlive any callback still on its way.
 */
paras::client::Context& clientContext()
{
    static paras::client::Context* context = 0;
    LockGuard lock(contextMutex());
    if(context == 0)
        context = new paras::client::Context();     // EPICS_PVA_*, EPICS_PVA_TLS_*, EPICS_CA_*
    return *context;
}

std::string defaultProvider()
{
    const char* v = std::getenv("PSEQ_PROVIDER");
    return v != 0 && std::string(v) == "ca" ? "ca" : "pva";
}

/**
 * @brief The two protocols address a field differently. pvAccess serves one
 *        structure per PV, so a field is a path inside it ("alarm.severity").
 *
 * Channel Access serves each record field as its own channel, so the field
 * becomes part of the name ("M1R1:LLRF:AMP.HIHI").
 */
void resolvePv(const PvSpec& spec, std::string& channelName, std::string& field, bool& pva)
{
    std::string name = spec.pv;
    if(name.compare(0, 6, "pva://") == 0)
    {
        pva = true;
        name.erase(0, 6);
    }
    else if(name.compare(0, 5, "ca://") == 0)
    {
        pva = false;
        name.erase(0, 5);
    }
    else
        pva = defaultProvider() == "pva";
    field.clear();
    if(!spec.field.empty())
    {
        if(pva)
            field = spec.field;                     // a path in the structure
        else
            name += "." + spec.field;               // a record field
    }
    channelName = (pva ? "pva://" : "ca://") + name;
}

/**
 * @brief Converts what the client delivers (Data: value, alarm, time stamp and,
 *        for pvAccess, the whole structure) into the engine's simpler PvData.
 *
 * A guard works on numbers, so every value is also given as a double.
 */
PvData toPvData(const Data& d, const std::string& field)
{
    PvData p;
    p.connected = true;
    p.hasValue = true;
    p.severity = d.alarm.severity < 0 ? 0 : d.alarm.severity > 3 ? 3 : d.alarm.severity;
    Value v = d.value;
    if(!field.empty())
    {
        if(!d.structure.has(field))
        {
            /* The server's structure has no such field: no value (rule 9). */
            p.hasValue = false;
            p.text = "no field " + field;
            return p;
        }
        v = d.structure.value(field);
    }
    if(v.empty())
    {
        p.hasValue = false;
        return p;
    }
    p.text = v.toString();
    if(v.kind() == Value::STRING)
    {
        /* A string PV: guards compare numbers, so a numeric string counts as
         * its number; other text is 0 and kept in `text` for put actions. */
        char* end = 0;
        const double n = std::strtod(p.text.c_str(), &end);
        p.number = end != p.text.c_str() && *end == '\0' ? n : 0.0;
    }
    else
        p.number = v.toDouble();                    // enum: the state index
    return p;
}

/** @brief What the client tasks may touch after close(): nothing but this. */
struct ClientBackend::Shared
{
    pva::osal::IMutex* mutex;
    IPvSink* sink;
    /** @brief No sink yet; a mutex. */
    Shared() : mutex(pva::osal::createMutex()), sink(0) {}
    /** @brief Frees the mutex. */
    ~Shared() { delete mutex; }
};

/**
 * @brief A backend with its shared state (kept alive by pending callbacks).
 */
ClientBackend::ClientBackend() : shared_(std::make_shared<Shared>()) {}

/** @brief Closes the PVs. */
ClientBackend::~ClientBackend()
{
    close();
}

/**
 * @brief For each PV of the machine: create a channel (the client searches for
 *        it and connects in the background), ask to be told about connection
 *        changes and, for monitored PVs, subscribe.
 */
bool ClientBackend::open(const Definition& def, unsigned defaultQueue, IPvSink& sink, std::string& error)
{
    (void)error;
    {
        LockGuard lock(*shared_->mutex);
        shared_->sink = &sink;
    }
    paras::client::Context& context = clientContext();
    pvs_.assign(def.pvs.size(), Pv());
    for(std::size_t i = 0; i < def.pvs.size(); ++i)
    {
        Pv& p = pvs_[i];
        resolvePv(def.pvs[i], p.channelName, p.field, p.pva);
        p.channel = context.channel(p.channelName);
        const int index = static_cast<int>(i);
        // Each callback holds a weak_ptr: it does not keep Shared alive. If the
        // backend is gone, weak.lock() returns empty and the callback does nothing.
        std::weak_ptr<Shared> weak = shared_;
        p.channel->onConnection([weak, index](bool up)
        {
            std::shared_ptr<Shared> s = weak.lock();
            if(!s)
                return;
            LockGuard lock(*s->mutex);
            if(s->sink)
                s->sink->pvConnection(index, up);
        });
        if(def.pvs[i].monitor)
        {
            paras::client::MonitorOptions options;
            // Monitor queue: how many updates the server keeps for us if we are slow.
            // With a queue the machine sees every change (a short pulse too), not only
            // the latest value.
            options.queueSize = def.pvs[i].queue != 0 ? def.pvs[i].queue : defaultQueue;
            const std::string field = p.field;
            p.subscription = p.channel->monitor(
                // Updates on value and alarm changes (EPICS DBE_VALUE | DBE_ALARM), so a
                // guard on a PV's severity sees the alarm change too.
                paras::client::kEventValue | paras::client::kEventAlarm,
                [weak, index, field](const Data& d)
                {
                    std::shared_ptr<Shared> s = weak.lock();
                    if(!s)
                        return;
                    const PvData value = toPvData(d, field);
                    LockGuard lock(*s->mutex);
                    if(s->sink)
                        s->sink->pvValue(index, value);
                },
                options);
        }
    }
    return true;
}

/**
 * @brief A put always asks for completion: the server answers when the record
 *        has processed (put-callback).
 *
 * The engine decides whether to wait for it. putFields() writes a field inside
 * the structure instead of value.
 */
bool ClientBackend::sendPut(int pv, bool isString, double number, const std::string& text, bool wait,
                            uint64_t token)
{
    if(pv < 0 || static_cast<std::size_t>(pv) >= pvs_.size() || !pvs_[pv].channel)
        return false;
    Pv& p = pvs_[pv];
    const Value value = isString ? Value(text) : Value(number);
    std::weak_ptr<Shared> weak = shared_;
    paras::client::PutCallback done = [weak, token](const paras::client::Status& status)
    {
        std::shared_ptr<Shared> s = weak.lock();
        if(!s)
            return;
        LockGuard lock(*s->mutex);
        if(s->sink)
            s->sink->pvPutDone(token, status.ok, status.ok ? std::string() : status.message);
    };
    (void)wait;     // the engine waits only with wait; without, a failure is still logged
    if(!p.field.empty())
        return p.channel->putFields(std::vector<std::pair<std::string, Value> >(1, std::make_pair(p.field, value)),
                                    done);
    return p.channel->put(value, done);
}

bool ClientBackend::put(int pv, double value, bool wait, uint64_t token)
{
    return sendPut(pv, false, value, std::string(), wait, token);
}

bool ClientBackend::putString(int pv, const std::string& value, bool wait, uint64_t token)
{
    return sendPut(pv, true, 0.0, value, wait, token);
}

bool ClientBackend::get(int pv, uint64_t token)
{
    if(pv < 0 || static_cast<std::size_t>(pv) >= pvs_.size() || !pvs_[pv].channel)
        return false;
    Pv& p = pvs_[pv];
    if(!p.channel->connected())
        return false;
    std::weak_ptr<Shared> weak = shared_;
    const std::string field = p.field;
    p.channel->get([weak, token, field](const paras::client::Status& status, const Data& d)
    {
        std::shared_ptr<Shared> s = weak.lock();
        if(!s)
            return;
        const PvData value = status.ok ? toPvData(d, field) : PvData();
        LockGuard lock(*s->mutex);
        if(s->sink)
            s->sink->pvGetDone(token, status.ok, value, status.ok ? std::string() : status.message);
    });
    return true;
}

/**
 * @brief First cut the sink (callbacks arriving now are dropped), then cancel
 *        subscriptions and close channels.
 */
void ClientBackend::close()
{
    {
        LockGuard lock(*shared_->mutex);
        shared_->sink = 0;
    }
    for(std::size_t i = 0; i < pvs_.size(); ++i)
    {
        if(pvs_[i].subscription)
            pvs_[i].subscription->cancel();
        if(pvs_[i].channel)
            pvs_[i].channel->close();
    }
    pvs_.clear();
}

std::vector<std::string> ClientBackend::describe() const
{
    std::vector<std::string> out;
    for(std::size_t i = 0; i < pvs_.size(); ++i)
    {
        const Pv& p = pvs_[i];
        std::ostringstream o;
        o << p.channelName << (p.field.empty() ? "" : " field " + p.field) << "  "
          << (p.channel && p.channel->connected() ? "connected" : "NOT connected");
        out.push_back(o.str());
    }
    return out;
}

} // namespace pseq
