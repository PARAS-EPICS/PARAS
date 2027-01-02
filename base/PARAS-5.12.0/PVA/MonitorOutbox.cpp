// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file MonitorOutbox.cpp
 * @brief The queue between record processing and one monitor's sender: updates
 *        are added (changed-bits merged into the pending one when the client
 *        has no free queue slot, so the newest value always gets through) and
 *        the sender takes them in order.
 *
 * An overrun is flagged to the client.
 */
#include "MonitorOutbox.h"

/**
 * @brief An open, empty outbox with its mutex and the two events (new update,
 *        send done).
 */
MonitorOutbox::MonitorOutbox()
    : closed_(false),
      inFlight_(false),
      inFlightKey_(),
      lastSentKey_(),
      overruns_(0),
      mutex_(pva::osal::createMutex()),
      wakeup_(pva::osal::createEvent()),
      sendDone_(pva::osal::createEvent())
{
    inFlightKey_.serverChannelID = inFlightKey_.requestID = 0;
    lastSentKey_.serverChannelID = lastSentKey_.requestID = 0;
}

/**
 * @brief Frees the mutex and events.
 *
 * The owner closes the outbox and stops its sender first.
 */
MonitorOutbox::~MonitorOutbox()
{
    delete sendDone_;
    delete wakeup_;
    delete mutex_;
}

bool MonitorOutbox::valid() const
{
    return mutex_ != nullptr && wakeup_ != nullptr && sendDone_ != nullptr;
}

/**
 * @brief Queue an update for one monitor.
 *
 * If a newer value was already queued or sent, this update's changed fields are
 * merged into the newest pending one (or carried to the next), because a
 * partial changed set (a PUT) must not be lost. A full queue merges into its
 * last entry: the newest value always gets through.
 */
void MonitorOutbox::post(const MonitorKey& key,
                         const TypeDef& type,
                         const PVValue& value,
                         const BitSet& changed,
                         uint64_t sequence)
{
    if(!valid())
        return;

    {
        pva::osal::LockGuard lock(*mutex_);
        if(closed_)
            return;

        Slot& slot = slots_[key];
        if(sequence <= slot.newestSequence)
        {
            /*
             * A newer value was already queued or sent; keep it, but not at
             * the cost of this post's changed fields. Changed sets can be
             * partial (a PUT reports only what it changed), so a newer post
             * does not necessarily name them. Its value already contains
             * this update's effect, so marking the fields is enough: merge
             * them into the newest pending update, or carry them to the next.
             */
            if(!slot.queue.empty())
                slot.queue.back().changed.merge(changed);
            else
                slot.carriedChanged.merge(changed);
            return;
        }
        slot.newestSequence = sequence;

        BitSet merged = changed;
        if(!slot.carriedChanged.empty())
        {
            merged.merge(slot.carriedChanged);
            slot.carriedChanged.clear();
        }
        if(slot.queue.size() < slot.capacity)
        {
            slot.queue.push_back(Update());
            Update& u = slot.queue.back();
            u.key = key;
            u.type = &type;
            u.value = value;
            u.changed = merged;
            u.sequence = sequence;
        }
        else
        {
            /* Full: the newest pending update takes this value. Fields set in
             * both lose their earlier value: they are overrun. */
            Update& u = slot.queue.back();
            const size_t bits = u.changed.size() < merged.size() ? u.changed.size() : merged.size();
            for(size_t b = 0; b < bits; ++b)
                if(u.changed.test(b) && merged.test(b))
                    u.overrun.set(b);
            u.changed.merge(merged);
            u.type = &type;
            u.value = value;
            u.sequence = sequence;
            ++overruns_;
        }
    }

    wakeup_->signal();
}

/**
 * @brief Drop a monitor's slot; if a send of it is under way, wait until it is
 *        finished.
 */
void MonitorOutbox::forget(const MonitorKey& key)
{
    if(!valid())
        return;

    for(;;)
    {
        {
            pva::osal::LockGuard lock(*mutex_);
            slots_.erase(key);
            if(!(inFlight_ && inFlightKey_ == key))
                return;
        }
        /* The slot is gone, so next() cannot pick this monitor again; only
         * the send already under way remains. Wait for finished(). */
        sendDone_->wait();
    }
}

/**
 * @brief The sender's next update, round-robin over the monitors, one per
 *        monitor per turn, so one deep queue cannot starve the others.
 */
bool MonitorOutbox::next(Update& update)
{
    if(!valid())
        return false;

    for(;;)
    {
        {
            pva::osal::LockGuard lock(*mutex_);
            if(closed_)
                return false;

            /* Round-robin: continue after the last monitor served, wrap. */
            SlotMap::iterator start = slots_.upper_bound(lastSentKey_);
            SlotMap::iterator chosen = slots_.end();
            for(SlotMap::iterator it = start; it != slots_.end(); ++it)
                if(!it->second.queue.empty()) { chosen = it; break; }
            if(chosen == slots_.end())
                for(SlotMap::iterator it = slots_.begin(); it != start; ++it)
                    if(!it->second.queue.empty()) { chosen = it; break; }

            if(chosen != slots_.end())
            {
                /* One update per monitor per turn: a deep queue cannot starve
                 * the other monitors of this connection. */
                Slot& slot = chosen->second;
                update = slot.queue.front();
                slot.queue.pop_front();

                /* Taken and marked in flight in the same critical section:
                 * forget() either removed the slot before this point or will
                 * wait for finished(). */
                inFlight_ = true;
                inFlightKey_ = chosen->first;
                lastSentKey_ = chosen->first;
                return true;
            }
        }

        wakeup_->wait();
    }
}

void MonitorOutbox::finished()
{
    if(!valid())
        return;

    {
        pva::osal::LockGuard lock(*mutex_);
        inFlight_ = false;
    }
    sendDone_->signal();
}

void MonitorOutbox::close()
{
    if(!valid())
        return;

    {
        pva::osal::LockGuard lock(*mutex_);
        closed_ = true;
        slots_.clear();
    }
    wakeup_->signal();
}

bool MonitorOutbox::idle() const
{
    if(!valid())
        return true;

    pva::osal::LockGuard lock(*mutex_);
    if(inFlight_)
        return false;
    for(SlotMap::const_iterator it = slots_.begin(); it != slots_.end(); ++it)
        if(!it->second.queue.empty())
            return false;
    return true;
}

/**
 * @brief The queue size a client asked for (pvRequest record[queueSize]), kept
 *        between 1 and PARAS_PVA_MONITOR_QUEUE_MAX (default 32).
 */
size_t MonitorOutbox::clampQueueSize(long long requested)
{
    if(requested < 1)
        return 1;
    if(requested > PARAS_PVA_MONITOR_QUEUE_MAX)
        return PARAS_PVA_MONITOR_QUEUE_MAX;
    return static_cast<size_t>(requested);
}

void MonitorOutbox::setQueueSize(const MonitorKey& key, size_t queueSize)
{
    if(!valid())
        return;
    pva::osal::LockGuard lock(*mutex_);
    if(!closed_)
        slots_[key].capacity = clampQueueSize(static_cast<long long>(queueSize));
}

uint64_t MonitorOutbox::overruns() const
{
    if(!valid())
        return 0;
    pva::osal::LockGuard lock(*mutex_);
    return overruns_;
}
