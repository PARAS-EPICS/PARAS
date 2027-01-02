// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file MonitorQueueTest.cpp
 * @brief Monitor queue (MonitorOutbox, pvRequest record[queueSize=N]):
 *   - default queue of 1: a newer post replaces the pending one, overrun
 *     bits mark the fields whose earlier value was lost (as before 4.15,
 *     plus the overrun bits);
 *   - queue of N: N updates kept in order, then the newest pending one takes
 *     further values, with overrun bits and the overrun count;
 *   - stale posts only add changed bits; one update per monitor per turn
 *     (round robin); forget() drops the queue; sizes clamped to
 *     1..PARAS_PVA_MONITOR_QUEUE_MAX.
 */
#include "PVA/MonitorOutbox.h"
#include "PVA/TypeDef.h"

#include <cstdio>
#include <string>

static int failures = 0, checks = 0;
#define CHECK(c) do { ++checks; if(!(c)) { ++failures; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while(0)

/** @brief A value tree with value = `v`. */
static PVValue valueOf(double v)
{
    PVValue p;
    p.setFloat64("value", v);
    return p;
}

/** @brief The value carried by an update. */
static double valueIn(const MonitorOutbox::Update& u)
{
    const PVValue::Node* n = u.value.find("value");
    return n != nullptr ? n->float64Value : -1;
}

/** @brief The bits set in a BitSet, in order. */
static BitSet bits(std::initializer_list<size_t> list)
{
    BitSet b;
    for(size_t i : list)
        b.set(i);
    return b;
}

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    TypeDef type(Struct, "epics:nt/NTScalar:1.0");
    type.addField(type.root(), Float64, "value");
    type.assignOffsets();
    MonitorKey a; a.serverChannelID = 1; a.requestID = 1;
    MonitorKey b; b.serverChannelID = 2; b.requestID = 1;
    uint64_t seq = 100;

    {   // default: one pending update, the newest value; overrun bits
        MonitorOutbox box;
        box.post(a, type, valueOf(1), bits({1}), ++seq);
        box.post(a, type, valueOf(2), bits({1}), ++seq);
        box.post(a, type, valueOf(3), bits({1, 2}), ++seq);
        MonitorOutbox::Update u;
        CHECK(box.next(u) && valueIn(u) == 3 && u.changed.test(1) && u.changed.test(2));
        CHECK(u.overrun.test(1) && !u.overrun.test(2));       // field 2 changed only once
        box.finished();
        CHECK(box.idle() && box.overruns() == 2);
    }
    {   // queue of 4: four updates in order, then merged into the 4th
        MonitorOutbox box;
        box.setQueueSize(a, 4);
        for(int i = 1; i <= 6; ++i)
            box.post(a, type, valueOf(i), bits({1}), ++seq);
        MonitorOutbox::Update u;
        double got[4] = {0, 0, 0, 0};
        bool overrun[4] = {false, false, false, false};
        for(int i = 0; i < 4; ++i)
        {
            CHECK(box.next(u));
            got[i] = valueIn(u);
            overrun[i] = u.overrun.test(1);
            box.finished();
        }
        CHECK(got[0] == 1 && got[1] == 2 && got[2] == 3 && got[3] == 6);
        CHECK(!overrun[0] && !overrun[1] && !overrun[2] && overrun[3]);
        CHECK(box.idle() && box.overruns() == 2);
    }
    {   // a queue drained as fast as it fills loses nothing
        MonitorOutbox box;
        box.setQueueSize(a, 2);
        int received = 0;
        for(int i = 1; i <= 1000; ++i)
        {
            box.post(a, type, valueOf(i), bits({1}), ++seq);
            if(i % 2 == 0)
                for(int k = 0; k < 2; ++k)
                {
                    MonitorOutbox::Update u;
                    CHECK(box.next(u) && valueIn(u) == i - 1 + k);
                    box.finished();
                    ++received;
                }
        }
        CHECK(received == 1000 && box.overruns() == 0);
    }
    {   // stale post: its changed bits join the newest pending update
        MonitorOutbox box;
        box.setQueueSize(a, 3);
        const uint64_t old = ++seq;
        box.post(a, type, valueOf(1), bits({1}), ++seq);
        box.post(a, type, valueOf(2), bits({1}), ++seq);
        box.post(a, type, valueOf(0), bits({3}), old);       // older than both
        MonitorOutbox::Update u1, u2, u3;
        CHECK(box.next(u1) && valueIn(u1) == 1 && !u1.changed.test(3));
        box.finished();
        CHECK(box.next(u2) && valueIn(u2) == 2 && u2.changed.test(3));
        box.finished();
        CHECK(box.idle());
    }
    {   // round robin: one update per monitor per turn
        MonitorOutbox box;
        box.setQueueSize(a, 8);
        box.setQueueSize(b, 8);
        for(int i = 1; i <= 3; ++i)
        {
            box.post(a, type, valueOf(i), bits({1}), ++seq);
            box.post(b, type, valueOf(10 + i), bits({1}), ++seq);
        }
        std::string order;
        MonitorOutbox::Update u;
        for(int i = 0; i < 6; ++i)
        {
            CHECK(box.next(u));
            order += u.key.serverChannelID == 1 ? 'a' : 'b';
            box.finished();
        }
        CHECK(order == "ababab" || order == "bababa");
    }
    {   // forget drops the whole queue; sizes are clamped
        MonitorOutbox box;
        box.setQueueSize(a, 5);
        for(int i = 1; i <= 5; ++i)
            box.post(a, type, valueOf(i), bits({1}), ++seq);
        box.forget(a);
        CHECK(box.idle());
        CHECK(MonitorOutbox::clampQueueSize(0) == 1 && MonitorOutbox::clampQueueSize(-5) == 1 &&
              MonitorOutbox::clampQueueSize(7) == 7 &&
              MonitorOutbox::clampQueueSize(1000000) == PARAS_PVA_MONITOR_QUEUE_MAX);
        box.setQueueSize(a, 1000000);
        for(int i = 1; i <= PARAS_PVA_MONITOR_QUEUE_MAX + 3; ++i)
            box.post(a, type, valueOf(i), bits({1}), ++seq);
        int n = 0;
        MonitorOutbox::Update u;
        while(!box.idle() && box.next(u))
        {
            ++n;
            box.finished();
        }
        CHECK(n == PARAS_PVA_MONITOR_QUEUE_MAX && box.overruns() == 3);
    }
    std::printf("MonitorQueueTest: %s (%d checks: default queue of 1 with overrun bits, queue of N in order, "
                "drain without loss, stale posts, round robin, forget, clamp to %d)\n",
                failures ? "FAIL" : "PASS", checks, PARAS_PVA_MONITOR_QUEUE_MAX);
    return failures ? 1 : 0;
}
