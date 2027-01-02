/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file MonitorOutbox.h
 * @brief The queue between record processing and one monitor's sender: updates
 *        are added (changed-bits merged into the pending one when the client
 *        has no free queue slot, so the newest value always gets through) and
 *        the sender takes them in order.
 */
#ifndef PVA_MONITOR_OUTBOX_H
#define PVA_MONITOR_OUTBOX_H

#include <stddef.h>
#include <stdint.h>
#include <deque>
#include <map>

#include "BitSet.h"
#include "PVValue.h"
#include "TypeDef.h"
#include "OSAL/OSALEvent.h"
#include "OSAL/OSALMutex.h"

/* Largest monitor queue a client may ask for (pvRequest record[queueSize]).
 * Each queued update holds a copy of the value: lower it on targets with a
 * small heap (FreeRTOS: configTOTAL_HEAP_SIZE). */
#ifndef PARAS_PVA_MONITOR_QUEUE_MAX
#define PARAS_PVA_MONITOR_QUEUE_MAX 32
#endif

/**
 * @brief Identity of one monitor on one connection.
 *
 * The request ID alone is not used as the key: even though MONITOR INIT
 * enforces connection-wide request-ID uniqueness, keying by (channel, request)
 * guarantees that two monitors can never share a slot and exchange values or
 * schemas.
 */
struct MonitorKey
{
    uint32_t serverChannelID;
    uint32_t requestID;

    /** @brief Order by channel, then request (keys of a std::map). */
    bool operator<(const MonitorKey& other) const
    {
        return serverChannelID != other.serverChannelID
            ? serverChannelID < other.serverChannelID
            : requestID < other.requestID;
    }
    /** @brief Same channel and same request. */
    bool operator==(const MonitorKey& other) const
    {
        return serverChannelID == other.serverChannelID &&
               requestID == other.requestID;
    }
};

/**
 * @brief Per-connection queue of monitor events waiting to be sent.
 *
 * Producers (the IOC scanner, PUT handlers on any connection, MONITOR START)
 * call post(). post() copies the value under the outbox's own short lock and
 * wakes the connection's sender task; it never touches the network.
 *
 * Exactly one consumer, the owning connection's sender task, calls next()
 * and finished() around each send.
 *
 * Per monitor the outbox holds up to queueSize pending updates (default 1:
 * the latest value; a client asks for more with the pvRequest option
 * record[queueSize=N], capped at PARAS_PVA_MONITOR_QUEUE_MAX):
 *   - Queueing: each post is queued while fewer than queueSize are pending,
 *     so a subscriber that is briefly slower than the record (a network
 *     stall, an archiver flushing) still receives every update.
 *   - Coalescing: with the queue full, a newer post replaces the newest
 *     pending one; changed bit sets are OR-ed, so the full initial event
 *     after START stays full, and the fields whose earlier value is lost are
 *     set in the update's overrun bit set (sent in the MONITOR event, as
 *     pvAccess specifies), so the client can tell.
 *   - Memory: each pending update holds a copy of the value, so a monitor
 *     can hold queueSize copies (4096 doubles: 32 KB each). The cap bounds
 *     it on small targets.
 *   - Ordering: each post carries the PVDatabase::nextUpdateSequence() value
 *     taken when its value was copied. The value of a post that is not newer
 *     than the last one accepted for that monitor is dropped, but its changed
 *     bits are kept: merged into the pending update, or carried to the next
 *     accepted one. Changed sets may be partial (PUTs), so dropping them
 *     could hide a field change from the subscriber.
 *
 * Lifecycle guarantee (STOP / DESTROY / channel destroy):
 *   Once forget(key) returns, no event for that monitor is being sent and
 *   none will start. next() takes an update and marks it in flight inside
 *   one critical section, and forget() removes the slot and then waits for
 *   any in-flight send of that monitor to finish, so there is no window in
 *   which a taken-but-unsent update can escape a STOP. An event whose send
 *   had already begun when STOP arrived completes first; that wait is bounded
 *   by the socket send timeout.
 */
class MonitorOutbox
{
public:
    /**
     * @brief One queued update of one monitor: the record's value and layout,
     *        the changed bits, the overrun bits and a sequence number.
     */
    struct Update
    {
        MonitorKey key;
        /* Points at the record's schema. Records are never removed from
         * PVDatabase and their TypeDef never changes, so this stays valid. */
        const TypeDef* type;
        PVValue value;
        BitSet changed;
        BitSet overrun;    // fields that changed more than once: earlier values merged away
        uint64_t sequence;
    };

    MonitorOutbox();
    ~MonitorOutbox();

    /**
     * @brief False if an OS primitive could not be created (for example a
     *        FreeRTOS heap exhaustion).
     *
     * An invalid outbox accepts no posts and next() returns false at once; the
     * owner must not start a sender task for it.
     */
    bool valid() const;

    /**
     * @brief Queue an update for one monitor.
     *
     * Ignored after close().
     */
    void post(const MonitorKey& key,
              const TypeDef& type,
              const PVValue& value,
              const BitSet& changed,
              uint64_t sequence);

    /**
     * @brief Pending updates kept for one monitor (1 ..
     *
     * PARAS_PVA_MONITOR_QUEUE_MAX; other values are clamped). Set at MONITOR
     * START, before the first post.
     */
    void setQueueSize(const MonitorKey& key, size_t queueSize);
    static size_t clampQueueSize(long long requested);
    /**
     * @brief Updates merged away because a monitor's queue was full (all
     *        monitors of this outbox, since creation).
     *
     * Diagnostics.
     */
    uint64_t overruns() const;

    /**
     * @brief Drop the monitor's pending update and ordering state, then wait
     *        until no send for it is in flight (see the lifecycle guarantee
     *        above).
     *
     * Call it only from the connection's own (receive/owner) thread, one call
     * at a time; never from the sender task, and never while holding the
     * monitor registry lock or the connection's send mutex.
     */
    void forget(const MonitorKey& key);

    /**
     * @brief Consumer: block until an update is pending, move it into `update`,
     *        mark it in flight and return true.
     *
     * Returns false once closed.
     */
    bool next(Update& update);

    /**
     * @brief Consumer: the update returned by next() has been sent (or failed).
     */
    void finished();

    /** @brief Stop accepting updates and release the consumer from next(). */
    void close();

    /**
     * @brief True when nothing is pending and nothing is in flight.
     *
     * For tests and diagnostics; the answer can change as soon as it returns.
     */
    bool idle() const;

private:
    /** @brief The queue of one monitor, with the size its client asked for. */
    struct Slot
    {
        /** @brief An empty queue of one update. */
        Slot() : queue(), capacity(1), newestSequence(0) {}
        std::deque<Update> queue;   // oldest first
        size_t capacity;
        uint64_t newestSequence;
        /* Changed bits of late (out-of-order) posts that arrived after the
         * newer update was already taken for sending; added to the next
         * accepted post. */
        BitSet carriedChanged;
    };
    typedef std::map<MonitorKey, Slot> SlotMap;

    MonitorOutbox(const MonitorOutbox&);
    MonitorOutbox& operator=(const MonitorOutbox&);

    SlotMap slots_;
    bool closed_;
    bool inFlight_;
    MonitorKey inFlightKey_;
    MonitorKey lastSentKey_;   ///< round-robin position, so no monitor starves
    uint64_t overruns_;

    pva::osal::IMutex* mutex_;
    pva::osal::IEvent* wakeup_;    ///< signalled by post() and close()
    pva::osal::IEvent* sendDone_;  ///< signalled by finished(); awaited by forget()
};

#endif
