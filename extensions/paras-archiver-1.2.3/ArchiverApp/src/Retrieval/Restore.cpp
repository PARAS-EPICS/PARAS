// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file Restore.cpp
 * @brief PARAS archive restore.
 *
 * See Restore.h.
 */
#include "Restore.h"

#include <algorithm>
#include <chrono>
#include <memory>
#include <mutex>
#include <thread>

namespace paras {
namespace archiver {

namespace {

/** @brief The state of one put, shared with its callback. */
struct Pending
{
    std::mutex m;
    bool done;
    client::Status status;
    /** @brief Not done. */
    Pending() : m(), done(false), status() {}
};

/** @brief Monotonic time in seconds. */
double steadySeconds()
{
    using namespace std::chrono;
    return duration_cast<duration<double> >(steady_clock::now().time_since_epoch()).count();
}

} // namespace

/** @brief An outcome as text. */
const char* outcomeName(RestoreResult::Outcome o)
{
    switch(o)
    {
    case RestoreResult::WRITTEN: return "written";
    case RestoreResult::CHECKED: return "checked";
    case RestoreResult::SKIPPED: return "skipped";
    default: return "failed";
    }
}

/**
 * @brief Restoring a snapshot puts archived values back into the PVs.
 *
 * Only plain values can be written back: a connection event, or a PV archived
 * only as a whole structure, is reported as skipped with the reason.
 */
bool restoreValue(const db::Sample& s, client::Value& value, std::string& why)
{
    if(!s.isValue())
    {
        why = "a " + s.event + " event, not a value";
        return false;
    }
    switch(s.kind)
    {
    case db::Sample::NUMBER:
        if(s.numbers.empty())
        {
            why = "empty array";
            return false;
        }
        value = s.array ? client::Value(s.numbers) : client::Value(s.numbers[0]);
        return true;
    case db::Sample::STRING:
        value = s.array ? client::Value(s.strings) : client::Value(s.strings.empty() ? std::string() : s.strings[0]);
        return true;
    case db::Sample::ENUM:
        value = client::Value::enumIndex(s.enumIndex);
        return true;
    default:
        why = s.structureJson.empty() ? "no value archived"
                                      : "stored as a structure only (restore its member PVs)";
        return false;
    }
}

/**
 * @brief Connect every channel first, then write every value with completion,
 *        all within one timeout; each PV gets its own outcome (done, failed,
 *        skipped) so the operator sees exactly what was restored.
 */
std::vector<RestoreResult> restore(client::Context& context, const std::vector<db::Sample>& samples,
                                   const RestoreOptions& options)
{
    std::vector<RestoreResult> results(samples.size());
    std::vector<std::shared_ptr<client::Channel> > channels(samples.size());
    std::vector<client::Value> values(samples.size());
    const double deadline = steadySeconds() + options.timeoutSeconds;

    for(std::size_t i = 0; i < samples.size(); ++i)
    {
        const db::Sample& s = samples[i];
        results[i].pv = s.pv;
        results[i].value = s.valueJson();
        std::string why;
        if(!restoreValue(s, values[i], why))
        {
            results[i].outcome = RestoreResult::SKIPPED;
            results[i].message = why;
            continue;
        }
        std::string protocol = options.protocol.empty() ? s.protocol : options.protocol;
        if(protocol != "ca" && protocol != "pva")
            protocol = "pva";
        channels[i] = context.channel(protocol + "://" + s.pv);
    }

    /* Connect all, then write all: one timeout for the whole set. */
    bool waiting = true;
    while(waiting && steadySeconds() < deadline)
    {
        waiting = false;
        for(std::size_t i = 0; i < channels.size(); ++i)
            if(channels[i] && !channels[i]->connected())
                waiting = true;
        if(waiting)
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }

    std::vector<std::shared_ptr<Pending> > pending(samples.size());
    for(std::size_t i = 0; i < channels.size(); ++i)
    {
        if(!channels[i])
            continue;
        if(!channels[i]->connected())
        {
            results[i].outcome = RestoreResult::FAILED;
            results[i].message = "not connected within the timeout";
            continue;
        }
        if(!channels[i]->writable())
        {
            results[i].outcome = RestoreResult::FAILED;
            results[i].message = "read-only (no write access)";
            continue;
        }
        if(options.dryRun)
        {
            results[i].outcome = RestoreResult::CHECKED;
            results[i].message = "connected and writable (dry run: not written)";
            continue;
        }
        std::shared_ptr<Pending> p = std::make_shared<Pending>();
        pending[i] = p;
        if(!channels[i]->put(values[i], [p](const client::Status& st) {
               std::lock_guard<std::mutex> l(p->m);
               p->status = st;
               p->done = true;
           }))
        {
            pending[i].reset();
            results[i].outcome = RestoreResult::FAILED;
            results[i].message = "put refused (disconnected)";
        }
    }

    const double putDeadline = std::max(deadline, steadySeconds() + 1.0);
    for(std::size_t i = 0; i < pending.size(); ++i)
    {
        if(!pending[i])
            continue;
        bool done = false;
        while(steadySeconds() < putDeadline)
        {
            {
                std::lock_guard<std::mutex> l(pending[i]->m);
                done = pending[i]->done;
            }
            if(done)
                break;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        std::lock_guard<std::mutex> l(pending[i]->m);
        if(!pending[i]->done)
        {
            results[i].outcome = RestoreResult::FAILED;
            results[i].message = "no put completion within the timeout";
        }
        else if(!pending[i]->status.ok)
        {
            results[i].outcome = RestoreResult::FAILED;
            results[i].message = pending[i]->status.message;
        }
        else
            results[i].outcome = RestoreResult::WRITTEN;
    }
    for(std::size_t i = 0; i < channels.size(); ++i)
        if(channels[i])
            channels[i]->close();
    return results;
}

} // namespace archiver
} // namespace paras
