// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file MonitorDeliveryTest.cpp
 * @brief Monitor delivery regression test.
 *
 *  1. A client whose socket blocks must not delay the publisher (scanner)
 *     or delivery to other clients.
 *  2. A failed send must shut the stream down (not close it from a foreign
 *     thread) and stop all further delivery to that client.
 *  3. Updates are delivered newest-last: a value copied earlier but
 *     published later (lower sequence number) is discarded.
 *  4. Outbox slots are keyed by (channel, request): two monitors with the
 *     same request ID never exchange values or schemas.
 *  5. MONITOR INIT rejects a request ID already used on the connection.
 *  6. STOP waits for an in-flight send and nothing is sent after it returns,
 *     including an update that was queued behind the in-flight one.
 *  7. Real Linux sockets: a client that stops reading cannot block STOP or
 *     teardown beyond the send timeout, and a client that disconnects while
 *     the sender is blocked releases it promptly.
 */
#include "PVA/PVAConnection.h"
#include "PVA/MonitorOutbox.h"
#include <sys/socket.h>
#include <unistd.h>
#include <atomic>
#include <functional>
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

/**
 * @brief Capture socket with two failure modes: a gate that makes send() block
 *        until opened, and a byte budget after which send() fails.
 */
class TestSocket : public pva::osal::ITcpSocket
{
public:
    /** @brief An open gate, no failure, nothing sent. */
    TestSocket() : gateOpen_(true), failAfter_(-1), shutdownCalls_(0), sendCalls_(0) {}

    bool listen(uint16_t, int) override { return true; }
    pva::osal::ITcpSocket* accept() override { return nullptr; }
    int receive(uint8_t*, std::size_t) override { return -1; }
    void setReceiveTimeoutSeconds(int) override {}
    void setSendTimeoutMilliseconds(int) override {}
    void close() override {}

    int send(const uint8_t* data, std::size_t size) override
    {
        std::unique_lock<std::mutex> lock(mutex_);
        ++sendCalls_;
        gate_.wait(lock, [this] { return gateOpen_; });
        if(failAfter_ >= 0)
        {
            if(failAfter_ == 0)
                return -1;
            const std::size_t n = std::min<std::size_t>(size, failAfter_);
            failAfter_ -= static_cast<long>(n);
            sent_.insert(sent_.end(), data, data + n);
            return static_cast<int>(n);   // partial write, then failure
        }
        sent_.insert(sent_.end(), data, data + size);
        return static_cast<int>(size);
    }

    void shutdown() override
    {
        std::lock_guard<std::mutex> lock(mutex_);
        ++shutdownCalls_;
    }

    /** @brief Block sends (a stalled client). */
    void closeGate() { std::lock_guard<std::mutex> l(mutex_); gateOpen_ = false; }
    /** @brief Let sends through again. */
    void openGate()  { { std::lock_guard<std::mutex> l(mutex_); gateOpen_ = true; } gate_.notify_all(); }
    /** @brief Fail sends after `bytes` bytes. */
    void failAfter(long bytes) { std::lock_guard<std::mutex> l(mutex_); failAfter_ = bytes; }

    /** @brief Everything sent. */
    std::vector<uint8_t> sent() const { std::lock_guard<std::mutex> l(mutex_); return sent_; }
    /** @brief Bytes sent. */
    std::size_t sentBytes() const { std::lock_guard<std::mutex> l(mutex_); return sent_.size(); }
    /** @brief shutdown() calls. */
    int shutdownCalls() const { std::lock_guard<std::mutex> l(mutex_); return shutdownCalls_; }
    /** @brief send() calls. */
    int sendCalls() const { std::lock_guard<std::mutex> l(mutex_); return sendCalls_; }

private:
    mutable std::mutex mutex_;
    std::condition_variable gate_;
    bool gateOpen_;
    long failAfter_;
    int shutdownCalls_;
    int sendCalls_;
    std::vector<uint8_t> sent_;
};

/** @brief An IProcessVariable on a PVDatabase. */
class DatabaseService : public IProcessVariable
{
public:
    /** @brief A service on `db`. */
    explicit DatabaseService(PVDatabase& db) : db_(db) {}
    bool get(const std::string& name, PVSnapshot& snapshot) override {
        return db_.withRecord(name, [&](const PVRecord& record) {
            snapshot.name = record.name;
            snapshot.type = &record.type;
            snapshot.value = record.value;
        });
    }
    bool put(const std::string&, const PVValue&) override { return false; }
private:
    PVDatabase& db_;
};

static const char* const PV = "TEST:DELIVERY";
static const char* const PV2 = "TEST:DELIVERY2";

/** @brief Create a monitor on the connection (INIT and START). */
static void addMonitor(PVAConnection& connection, uint32_t channelID, uint32_t requestID)
{
    ChannelContext channel;
    channel.clientChannelID = channelID + 100;
    channel.serverChannelID = channelID;
    channel.channelName = PV;
    channel.monitors[requestID] = false;
    connection.channels[channelID] = channel;
}

static bool waitFor(const std::function<bool()>& condition, int timeoutMs = 2000)
{
    for(int i = 0; i < timeoutMs; ++i)
    {
        if(condition())
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return condition();
}

/**
 * @brief Set the record value and return a copy stamped with its sequence
 *        number, exactly as PARASIOC::processRecord() does.
 */
struct Copy { const TypeDef* type; PVValue value; uint64_t sequence; };
/** @brief Set the record's value and take a copy for publishing. */
static Copy setAndCopy(PVDatabase& database, double v)
{
    Copy copy;
    assert(database.withRecord(PV, [&](PVRecord& record) {
        assert(record.value.setFloat64("value", v));
        copy.type = &record.type;
        copy.value = record.value;
        copy.sequence = PVDatabase::nextUpdateSequence();
    }));
    return copy;
}

/** @brief True when the bytes from `from` contain the double `value`. */
static bool containsDouble(const std::vector<uint8_t>& bytes, std::size_t from, double v)
{
    uint8_t le[8];
    std::memcpy(le, &v, 8);  // host (x86) little-endian
    uint8_t be[8];
    for(int i = 0; i < 8; ++i) be[i] = le[7 - i];
    for(std::size_t i = from; i + 8 <= bytes.size(); ++i)
        if(std::memcmp(&bytes[i], le, 8) == 0 || std::memcmp(&bytes[i], be, 8) == 0)
            return true;
    return false;
}

/** @brief Create a channel without a monitor. */
static void addChannelOnly(PVAConnection& connection, uint32_t channelID, const char* pv)
{
    ChannelContext channel;
    channel.clientChannelID = channelID + 100;
    channel.serverChannelID = channelID;
    channel.channelName = pv;
    connection.channels[channelID] = channel;
}

/** @brief Append 32 bits little-endian. */
static void putLE32(std::vector<uint8_t>& out, uint32_t v)
{
    for(int i = 0; i < 4; ++i) out.push_back(static_cast<uint8_t>(v >> (8 * i)));
}

/** @brief A MONITOR INIT payload. */
static std::vector<uint8_t> monitorInit(uint32_t channelID, uint32_t requestID)
{
    std::vector<uint8_t> payload;
    putLE32(payload, channelID);
    putLE32(payload, requestID);
    payload.push_back(0x08);
    const uint8_t pvRequest[] = { 0x80, 0x00, 0x01, 0x05, 'f', 'i', 'e', 'l', 'd', 0x80, 0x00, 0x00 };
    payload.insert(payload.end(), pvRequest, pvRequest + sizeof(pvRequest));
    return payload;
}

/** @brief A MONITOR payload with subcommand `sub`. */
static std::vector<uint8_t> monitorCommand(uint32_t channelID, uint32_t requestID, uint8_t command)
{
    std::vector<uint8_t> payload;
    putLE32(payload, channelID);
    putLE32(payload, requestID);
    payload.push_back(command);
    return payload;
}

typedef std::chrono::steady_clock Clock;
/** @brief Milliseconds since `t0`. */
static long msSince(Clock::time_point t0)
{
    return static_cast<long>(std::chrono::duration_cast<std::chrono::milliseconds>(
        Clock::now() - t0).count());
}

/**
 * @brief Publish ever-newer values until the sender has been busy for 300 ms
 *        without draining, i.e. it is blocked in send() on a full socket.
 */
static bool fillUntilBlocked(PVDatabase& database, PVAConnection& connection)
{
    const Clock::time_point start = Clock::now();
    Clock::time_point busySince = Clock::now();
    double v = 1000.0;
    while(msSince(start) < 10000)
    {
        const Copy c = setAndCopy(database, v += 1.0);
        PVAConnection::publishMonitorUpdate(PV, *c.type, c.value, c.sequence);
        if(connection.monitorDeliveryIdle())
            busySince = Clock::now();
        else if(msSince(busySince) > 300)
            return true;
        std::this_thread::sleep_for(std::chrono::microseconds(50));
    }
    return false;
}

/** @brief Checks: real socket stall. */
static void testRealSocketStall(PVDatabase& database, IProcessVariable& service,
                                uint32_t requestID)
{
    const long sendTimeoutMs = 2000;   // PVAConnection's send timeout
    const long marginMs = 1000;

    // (a) STOP and teardown against a client that never reads.
    {
        int fds[2];
        assert(::socketpair(AF_UNIX, SOCK_STREAM, 0, fds) == 0);
        pva::osal::ITcpSocket* server = pva::osal::createTcpSocket(fds[0]);
        {
            PVAConnection connection(server, database, service);
            addMonitor(connection, 0x800, requestID);
            assert(connection.handleMonitorStart(0x800, requestID));
            assert(fillUntilBlocked(database, connection));

            Clock::time_point t0 = Clock::now();
            std::vector<uint8_t> stop = monitorCommand(0x800, requestID, 0x04);
            assert(connection.handleMonitor(stop.data(), stop.size()));
            const long stopMs = msSince(t0);
            assert(stopMs <= sendTimeoutMs + marginMs);
            std::printf("  stalled reader: STOP returned after %ld ms\n", stopMs);
        }
        server->close();
        delete server;
        ::close(fds[1]);
    }

    // (b) Teardown while the sender is blocked.
    {
        int fds[2];
        assert(::socketpair(AF_UNIX, SOCK_STREAM, 0, fds) == 0);
        pva::osal::ITcpSocket* server = pva::osal::createTcpSocket(fds[0]);
        PVAConnection* connection = new PVAConnection(server, database, service);
        addMonitor(*connection, 0x900, requestID);
        assert(connection->handleMonitorStart(0x900, requestID));
        assert(fillUntilBlocked(database, *connection));
        const Clock::time_point t0 = Clock::now();
        delete connection;
        const long teardownMs = msSince(t0);
        assert(teardownMs <= sendTimeoutMs + marginMs);
        std::printf("  stalled reader: teardown took %ld ms\n", teardownMs);
        server->close();
        delete server;
        ::close(fds[1]);
    }

    // (c) Client disconnects while the sender is blocked.
    {
        int fds[2];
        assert(::socketpair(AF_UNIX, SOCK_STREAM, 0, fds) == 0);
        pva::osal::ITcpSocket* server = pva::osal::createTcpSocket(fds[0]);
        {
            PVAConnection connection(server, database, service);
            addMonitor(connection, 0xA00, requestID);
            assert(connection.handleMonitorStart(0xA00, requestID));
            assert(fillUntilBlocked(database, connection));
            const Clock::time_point t0 = Clock::now();
            ::close(fds[1]);                                        // peer goes away
            assert(waitFor([&] { return connection.monitorDeliveryIdle(); }, 3000));
            const long releaseMs = msSince(t0);
            assert(releaseMs < sendTimeoutMs);                       // EPIPE, not the timeout
            assert(!connection.sendEchoRequest());                  // stream marked broken
            std::printf("  disconnect: sender released after %ld ms\n", releaseMs);
        }
        server->close();
        delete server;
    }
}

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    PVDatabase database;
    {
        PVRecord record;
        record.name = PV;
        record.type = TypeDef(Struct, "epics:nt/NTScalar:1.0");
        record.type.addField(record.type.root(), Float64, "value");
        record.type.assignOffsets();
        assert(record.value.setFloat64("value", 1.0));
        assert(database.add(std::move(record)));
    }
    {
        PVRecord record;
        record.name = PV2;
        record.type = TypeDef(Struct, "epics:nt/NTScalar:1.0");
        record.type.addField(record.type.root(), Int32, "value");
        record.type.assignOffsets();
        assert(record.value.setInt32("value", 5));
        assert(database.add(std::move(record)));
    }
    DatabaseService service(database);
    const uint32_t requestID = 0x20003000;

    // ---- 1. Stalled client does not block the publisher or other clients --
    {
        TestSocket stalled, healthy;
        PVAConnection slow(&stalled, database, service);
        PVAConnection fast(&healthy, database, service);
        addMonitor(slow, 0x100, requestID);
        addMonitor(fast, 0x200, requestID);

        stalled.closeGate();
        assert(slow.handleMonitorStart(0x100, requestID));
        assert(fast.handleMonitorStart(0x200, requestID));
        assert(waitFor([&] { return stalled.sendCalls() > 0; }));   // slow sender now blocked
        assert(waitFor([&] { return fast.monitorDeliveryIdle(); }));

        const std::size_t before = healthy.sentBytes();
        const Copy update = setAndCopy(database, 2.0);
        const auto t0 = std::chrono::steady_clock::now();
        PVAConnection::publishMonitorUpdate(PV, *update.type, update.value, update.sequence);
        const auto elapsed = std::chrono::steady_clock::now() - t0;
        assert(elapsed < std::chrono::milliseconds(50));            // publisher never waits on I/O
        assert(waitFor([&] { return fast.monitorDeliveryIdle(); }));
        assert(healthy.sentBytes() > before);                       // healthy client unaffected

        stalled.openGate();
        assert(waitFor([&] { return slow.monitorDeliveryIdle(); }));
        assert(containsDouble(stalled.sent(), 0, 2.0));             // slow client catches up
    }
    assert(PVAConnection::monitorRegistrationTotal() == 0);

    // ---- 2. A failed send shuts the stream down and stops delivery --------
    {
        TestSocket broken;
        PVAConnection connection(&broken, database, service);
        addMonitor(connection, 0x300, requestID);

        broken.failAfter(3);                                         // partial header, then error
        assert(connection.handleMonitorStart(0x300, requestID));
        assert(waitFor([&] { return broken.shutdownCalls() == 1; }));
        assert(waitFor([&] { return connection.monitorDeliveryIdle(); }));
        const int callsAfterFailure = broken.sendCalls();

        const Copy update = setAndCopy(database, 3.0);
        PVAConnection::publishMonitorUpdate(PV, *update.type, update.value, update.sequence);
        assert(connection.monitorDeliveryIdle());
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        assert(broken.sendCalls() == callsAfterFailure);             // no writes after failure
        assert(!connection.sendEchoRequest());                       // every sender sees it
        assert(broken.sendCalls() == callsAfterFailure);
    }

    // ---- 3. An older copy published late never overwrites a newer one ----
    {
        TestSocket socket;
        PVAConnection connection(&socket, database, service);
        addMonitor(connection, 0x400, requestID);

        socket.closeGate();
        assert(connection.handleMonitorStart(0x400, requestID));
        assert(waitFor([&] { return socket.sendCalls() > 0; }));    // initial event in flight

        const Copy older = setAndCopy(database, 40.0);
        const Copy newer = setAndCopy(database, 50.0);
        assert(older.sequence < newer.sequence);
        // Publish out of order, as two racing publisher threads could.
        PVAConnection::publishMonitorUpdate(PV, *newer.type, newer.value, newer.sequence);
        PVAConnection::publishMonitorUpdate(PV, *older.type, older.value, older.sequence);

        socket.openGate();
        assert(waitFor([&] { return connection.monitorDeliveryIdle(); }));
        const std::vector<uint8_t> bytes = socket.sent();
        assert(containsDouble(bytes, 0, 50.0));
        assert(!containsDouble(bytes, 0, 40.0));                     // stale value dropped
    }

    // ---- 4. Outbox keys include the channel ---------------------------------
    {
        const TypeDef* typeA = nullptr;
        const TypeDef* typeB = nullptr;
        assert(database.withRecord(PV, [&](const PVRecord& r) { typeA = &r.type; }));
        assert(database.withRecord(PV2, [&](const PVRecord& r) { typeB = &r.type; }));
        MonitorOutbox outbox;
        assert(outbox.valid());
        MonitorKey a; a.serverChannelID = 0x10; a.requestID = 7;
        MonitorKey b; b.serverChannelID = 0x20; b.requestID = 7;   // same request ID
        PVValue va;   // values are irrelevant here; the schema identifies the PV
        PVValue vb;
        BitSet all; all.set(0);
        outbox.post(a, *typeA, va, all, PVDatabase::nextUpdateSequence());
        outbox.post(b, *typeB, vb, all, PVDatabase::nextUpdateSequence());
        MonitorOutbox::Update u1, u2;
        assert(outbox.next(u1)); outbox.finished();
        assert(outbox.next(u2)); outbox.finished();
        assert(!(u1.key == u2.key));
        for(const MonitorOutbox::Update* u : { &u1, &u2 })
            assert(u->type == (u->key == a ? typeA : typeB));      // no cross-talk
        assert(outbox.idle());
        outbox.close();
        assert(!outbox.next(u1));
    }

    // ---- 5. MONITOR INIT enforces connection-wide request-ID uniqueness -----
    {
        TestSocket socket;
        PVAConnection connection(&socket, database, service);
        addChannelOnly(connection, 0x500, PV);
        addChannelOnly(connection, 0x600, PV2);
        std::vector<uint8_t> init1 = monitorInit(0x500, 0x77);
        assert(connection.handleMonitorInit(init1.data(), init1.size()));
        assert(connection.requestIdInUse(0x77));
        std::vector<uint8_t> sameChannel = monitorInit(0x500, 0x77);
        assert(!connection.handleMonitorInit(sameChannel.data(), sameChannel.size()));
        std::vector<uint8_t> otherChannel = monitorInit(0x600, 0x77);
        assert(!connection.handleMonitorInit(otherChannel.data(), otherChannel.size()));
        std::vector<uint8_t> fresh = monitorInit(0x600, 0x78);
        assert(connection.handleMonitorInit(fresh.data(), fresh.size()));
    }

    // ---- 6. STOP is synchronized with an in-flight send ---------------------
    {
        TestSocket socket;
        PVAConnection connection(&socket, database, service);
        addMonitor(connection, 0x700, requestID);
        setAndCopy(database, 60.0);

        socket.closeGate();
        assert(connection.handleMonitorStart(0x700, requestID));
        assert(waitFor([&] { return socket.sendCalls() > 0; }));    // initial event in flight

        const Copy queued = setAndCopy(database, 70.0);            // queued behind it
        PVAConnection::publishMonitorUpdate(PV, *queued.type, queued.value, queued.sequence);

        std::atomic<bool> stopped(false);
        std::thread stopper([&] {
            std::vector<uint8_t> stop = monitorCommand(0x700, requestID, 0x04);
            assert(connection.handleMonitor(stop.data(), stop.size()));
            stopped = true;
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        assert(!stopped);                                            // waits for the in-flight send
        socket.openGate();
        stopper.join();
        assert(stopped);

        // Nothing may start after STOP returned: the queued 70.0 is gone.
        const Copy late = setAndCopy(database, 80.0);
        PVAConnection::publishMonitorUpdate(PV, *late.type, late.value, late.sequence);
        assert(waitFor([&] { return connection.monitorDeliveryIdle(); }));
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        const std::vector<uint8_t> bytes = socket.sent();
        assert(containsDouble(bytes, 0, 60.0));
        assert(!containsDouble(bytes, 0, 70.0));
        assert(!containsDouble(bytes, 0, 80.0));
    }

    // ---- 7. Real sockets: stalled reader and disconnect --------------------
    testRealSocketStall(database, service, requestID);

    assert(PVAConnection::monitorRegistrationTotal() == 0);
    std::puts("MonitorDeliveryTest: PASS (stalled client isolated, failed send stops stream, stale updates dropped, (channel,request) keys, unique request IDs, STOP vs in-flight send, real-socket stall/disconnect)");
    return 0;
}
