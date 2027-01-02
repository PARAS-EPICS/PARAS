// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file OSALZephyrBackendTest.cpp
 * @brief Zephyr OSAL backend (OSAL/Zephyr), run on the host against the kernel
 *        shim in tools/zephyr_host_shim (make OS=LINUX test-zephyr-osal).
 *
 * Checks what the Zephyr backend does differently from the other ports:
 *  - tasks: join() returns after the function's captures are destroyed;
 *    stacks of ended tasks, detached or joined, are freed by the reaper;
 *  - priorities: PARAS 0..99 map monotonically into the Zephyr range;
 *  - sockets: shutdown() from another task ends a blocked receive();
 *    setReceiveTimeoutSeconds() gives -1 with errno EAGAIN; send after
 *    shutdown fails; a closed peer gives 0; UDP receiveFrom() is bounded;
 *  - time: no wall time before setCurrentTime(), then it advances.
 */
#include "OSALTask.h"
#include "OSALEvent.h"
#include "OSALMutex.h"
#include "OSALSocket.h"
#include "OSALTime.h"
#include "OSALAtomic.h"

#include <zephyr/kernel.h>           /* the host shim: zshim_live_stacks() */

#include <cerrno>
#include <cstdio>
#include <memory>

using namespace pva::osal;

static int g_failures = 0;

#define CHECK(cond, ...) do { \
    if(!(cond)) { ++g_failures; std::printf("FAIL %s:%d: ", __FILE__, __LINE__); \
                  std::printf(__VA_ARGS__); std::printf("\n"); } \
} while(0)

namespace {

/**
 * @brief Sets a flag when it goes out of scope (to see captures destroyed).
 */
struct Flag
{
    /** @brief Watch `f`. */
    explicit Flag(Atomic<bool>& f) : f_(f) {}
    /** @brief Set the flag. */
    ~Flag() { f_.store(true); }
    Atomic<bool>& f_;
};

/**
 * @brief The OSAL contract (as on Linux and RTEMS): the running task's copy of
 *        the function, with its captures, is gone by the time join() returns;
 *        the wrapper keeps its own copy until it is deleted.
 */
void testJoinDestroysCaptures()
{
    Atomic<bool> destroyed(false);
    std::shared_ptr<Flag> flag(new Flag(destroyed));
    ITask* task = createTask([flag]() { sleepMilliseconds(20); }, "join", 0u);
    CHECK(task->start(), "start");
    task->join();
    CHECK(flag.use_count() == 2, "task's copy destroyed when join() returns (use_count %ld)",
          (long)flag.use_count());
    delete task;
    CHECK(flag.use_count() == 1, "wrapper's copy destroyed with the wrapper");
    flag.reset();
    CHECK(destroyed.load(), "no copy left anywhere");
}

/** @brief Checks: reaper. */
void testReaper()
{
    Atomic<int> ran(0);
    for(int i = 0; i < 20; ++i)
    {
        ITask* task = createTask([&ran]() { sleepMilliseconds(10); ++ran; }, "det", 4096u, 50);
        CHECK(task->startDetached(), "startDetached %d", i);
        delete task;                                   /* detached: wrapper not needed */
    }
    ITask* joined = createTask([]() {}, "j", 0u);
    CHECK(joined->start(), "start joinable");
    delete joined;                                     /* destructor joins */

    for(int i = 0; i < 100 && (ran.load() < 20 || zshim_live_stacks() != 0); ++i)
        sleepMilliseconds(10);
    CHECK(ran.load() == 20, "all detached tasks ran (%d)", ran.load());
    CHECK(zshim_live_stacks() == 0, "all stacks freed by the reaper (%ld live)", zshim_live_stacks());
}

/** @brief Checks: priorities. */
void testPriorities()
{
    const int hi = nativeTaskPriority(99);
    const int lo = nativeTaskPriority(0);
    CHECK(hi == 2, "PARAS 99 -> 2 (got %d)", hi);
    CHECK(lo == K_LOWEST_APPLICATION_THREAD_PRIO, "PARAS 0 -> lowest (got %d)", lo);
    int previous = nativeTaskPriority(0);
    for(int p = 1; p <= 99; ++p)
    {
        const int z = nativeTaskPriority(p);
        CHECK(z <= previous, "monotonic at %d", p);       /* higher PARAS -> lower number */
        previous = z;
    }
    CHECK(nativeTaskPriority(kPriorityScanHigh) < nativeTaskPriority(kPriorityNetwork),
          "scan above network");
    const int d = nativeTaskPriority(kTaskPriorityDefault);
    CHECK(d > hi && d < lo, "default inside the range (%d)", d);
}

/** @brief Checks: event and mutex. */
void testEventAndMutex()
{
    IEvent* event = createEvent();
    CHECK(event != nullptr, "createEvent");
    event->signal();
    event->signal();                                   /* coalesces */
    event->wait();
    Atomic<bool> woke(false);
    ITask* waiter = createTask([&]() { event->wait(); woke.store(true); }, "evw", 0u);
    waiter->start();
    sleepMilliseconds(50);
    CHECK(!woke.load(), "second wait blocks (signals coalesced)");
    event->signalFromIsr();
    waiter->join();
    CHECK(woke.load(), "signalFromIsr wakes");
    delete waiter;
    delete event;

    IMutex* m = createRecursiveMutex();
    m->lock();
    m->lock();                                         /* nests */
    Atomic<bool> got(true);
    ITask* other = createTask([&]() { got.store(m->tryLock()); }, "try", 0u);
    other->start();
    other->join();
    delete other;
    CHECK(!got.load(), "tryLock from another task fails while held");
    m->unlock();
    m->unlock();
    CHECK(m->tryLock(), "tryLock when free");
    m->unlock();
    delete m;
}

/** @brief Checks: TCP. */
void testTcp()
{
    ITcpSocket* listener = createTcpSocket();
    CHECK(listener->listen(0, 4), "listen on a free port");
    const uint16_t port = listener->localPort();
    CHECK(port != 0, "localPort");
    if(port == 0)
        return;

    ITcpSocket* client = createTcpSocket();
    CHECK(client->connect("127.0.0.1", port, 1000), "connect");
    ITcpSocket* server = nullptr;
    for(int i = 0; i < 10 && server == nullptr; ++i)
        server = listener->accept();
    CHECK(server != nullptr, "accept");
    if(server == nullptr)
        return;

    uint8_t buf[16];

    /* Receive timeout -> -1, EAGAIN (PVA's echo-probe timeout). */
    server->setReceiveTimeoutSeconds(1);
    uint64_t t0 = monotonicMilliseconds();
    errno = 0;
    int n = server->receive(buf, sizeof buf);
    uint64_t dt = monotonicMilliseconds() - t0;
    CHECK(n == -1 && errno == EAGAIN, "timeout gives -1/EAGAIN (n=%d errno=%d)", n, errno);
    CHECK(dt >= 950 && dt < 1500, "timeout after ~1 s (%llu ms)", (unsigned long long)dt);

    /* Data arrives. */
    const uint8_t hello[] = { 'h', 'i' };
    CHECK(client->send(hello, 2) == 2, "client send");
    n = server->receive(buf, sizeof buf);
    CHECK(n == 2 && buf[0] == 'h', "receive data (n=%d)", n);
    CHECK(server->receiveFor(buf, sizeof buf, 0) == 0, "receiveFor(0): nothing waiting");
    client->send(hello, 2);
    CHECK(server->receiveFor(buf, sizeof buf, 500) == 2, "receiveFor gets data");

    /* shutdown() from another task ends a blocked receive (Zephyr's
     * zsock_shutdown does not). */
    server->setReceiveTimeoutSeconds(0);
    Atomic<int> result(1000);
    Atomic<int> resultErrno(0);
    ITask* receiver = createTask([&]() {
        uint8_t b[4];
        result.store(server->receive(b, sizeof b));
        resultErrno.store(errno);
    }, "rx", 0u);
    receiver->start();
    sleepMilliseconds(100);
    CHECK(result.load() == 1000, "receive is blocked");
    t0 = monotonicMilliseconds();
    server->shutdown();
    receiver->join();
    dt = monotonicMilliseconds() - t0;
    delete receiver;
    CHECK(result.load() == -1 && resultErrno.load() != EAGAIN,
          "blocked receive ends with an error after shutdown (n=%d errno=%d)", result.load(), resultErrno.load());
    CHECK(dt < 200, "within one slice (%llu ms)", (unsigned long long)dt);
    CHECK(server->send(hello, 2) == -1, "send after shutdown fails");
    server->close();
    delete server;

    /* Peer closes -> 0. */
    ITcpSocket* s2 = nullptr;
    ITcpSocket* c2 = createTcpSocket();
    CHECK(c2->connect("127.0.0.1", port, 1000), "connect 2");
    for(int i = 0; i < 10 && s2 == nullptr; ++i)
        s2 = listener->accept();
    CHECK(s2 != nullptr, "accept 2");
    if(s2 != nullptr)
    {
        c2->close();
        n = s2->receive(buf, sizeof buf);
        CHECK(n == 0, "peer closed gives 0 (n=%d)", n);
        CHECK(s2->receiveFor(buf, sizeof buf, 100) == -1, "receiveFor on closed peer gives -1");
        delete s2;
    }
    delete c2;
    delete client;
    delete listener;
}

/** @brief Checks: UDP. */
void testUdp()
{
    IUdpSocket* a = createUdpSocket();
    CHECK(a->bind(45876), "bind");
    CHECK(a->setBroadcastEnabled(true), "broadcast");
    uint8_t buf[8];
    char from[32];
    uint16_t fromPort = 0;
    const uint64_t t0 = monotonicMilliseconds();
    const int n = a->receiveFrom(buf, sizeof buf, from, sizeof from, fromPort);
    const uint64_t dt = monotonicMilliseconds() - t0;
    CHECK(n < 0 && dt >= 150 && dt < 400, "receiveFrom bounded to ~200 ms (n=%d, %llu ms)",
          n, (unsigned long long)dt);
    IUdpSocket* b = createUdpSocket();
    CHECK(b->bind(45877), "bind b");
    const uint8_t msg[] = { 1, 2, 3 };
    CHECK(b->sendTo(msg, 3, "127.0.0.1", 45876) == 3, "sendTo");
    CHECK(a->receiveFrom(buf, sizeof buf, from, sizeof from, fromPort) == 3 && fromPort == 45877,
          "receiveFrom gets the datagram and its source");
    delete a;
    delete b;
}

/** @brief Checks: time. */
void testTime()
{
    TimeStamp t;
    CHECK(!getCurrentTime(t), "no time before calibration");
    CHECK(!setCurrentTime(TimeStamp(10, 1000000000)), "reject ns >= 1e9");
    CHECK(setCurrentTime(TimeStamp(1700000000, 999000000)), "calibrate");
    sleepMilliseconds(50);
    CHECK(getCurrentTime(t), "time after calibration");
    const int64_t ms = (t.secondsPastEpoch - 1700000000) * 1000 + (t.nanoseconds - 999000000) / 1000000;
    CHECK(ms >= 45 && ms < 200, "advanced ~50 ms across a second boundary (%lld ms)", (long long)ms);
    CHECK(t.nanoseconds >= 0 && t.nanoseconds <= 999999999, "normalized ns");
}

} // namespace

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    testPriorities();
    testJoinDestroysCaptures();
    testEventAndMutex();
    testReaper();
    testTime();
    testTcp();
    testUdp();
    if(g_failures == 0)
        std::printf("OSALZephyrBackendTest: PASS\n");
    else
        std::printf("OSALZephyrBackendTest: %d failure(s)\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
