// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file MonitorRegistryTest.cpp
 * @brief Monitor registry: START twice gives one registration and one initial
 *        event; a stopped monitor receives nothing; a restart sends a fresh
 *        initial event; DESTROY removes the channel's and the global state; the
 *        same PV and request id on another connection is a separate entry;
 *        nothing is left registered at the end.
 */
#include "PVA/PVAConnection.h"
#include "PVA/BufferWriter.h"
#include "PVA/Serialization.h"
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <thread>
#include <vector>

/**
 * @brief Records everything sent.
 *
 * Monitor events are written by each connection's sender task, so access is
 * synchronized.
 */
class MonitorCaptureSocket : public pva::osal::ITcpSocket
{
public:
    bool listen(uint16_t, int) override { return true; }
    pva::osal::ITcpSocket* accept() override { return nullptr; }
    int send(const uint8_t* data, std::size_t size) override {
        std::lock_guard<std::mutex> lock(mutex_);
        sent_.insert(sent_.end(), data, data + size);
        return static_cast<int>(size);
    }
    int receive(uint8_t*, std::size_t) override { return -1; }
    void setReceiveTimeoutSeconds(int) override {}
    void setSendTimeoutMilliseconds(int) override {}
    void shutdown() override {}
    void close() override {}

    /** @brief Bytes sent. */
    std::size_t sentBytes() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return sent_.size();
    }

private:
    mutable std::mutex mutex_;
    std::vector<uint8_t> sent_;
};

/**
 * @brief Wait until the connection's monitor queue is drained, so byte counts
 *        can be compared deterministically after an asynchronous publish.
 */
static void waitForDelivery(const PVAConnection& connection)
{
    for(int i = 0; i < 2000 && !connection.monitorDeliveryIdle(); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    assert(connection.monitorDeliveryIdle());
}

/** @brief Publish the current value of PV `pv` to its monitors. */
static void publishCurrent(PVDatabase& database, const std::string& pv)
{
    const TypeDef* type = nullptr;
    PVValue value;
    uint64_t sequence = 0;
    assert(database.withRecord(pv, [&](const PVRecord& record) {
        type = &record.type;
        value = record.value;
        sequence = PVDatabase::nextUpdateSequence();
    }));
    PVAConnection::publishMonitorUpdate(pv, *type, value, sequence);
}

/** @brief An IProcessVariable on a PVDatabase. */
class MonitorDatabaseService : public IProcessVariable
{
public:
    /** @brief A service on `db`. */
    explicit MonitorDatabaseService(PVDatabase& db) : db_(db) {}
    bool get(const std::string& name, PVSnapshot& snapshot) override {
        return db_.withRecord(name, [&](const PVRecord& record) {
            snapshot.name = record.name;
            snapshot.type = &record.type;
            snapshot.value = record.value;
        });
    }
    bool put(const std::string& name, const PVValue& value) override {
        return db_.withRecord(name, [&](PVRecord& record) {
            record.value.mergeFrom(value);
        });
    }
private:
    PVDatabase& db_;
};

/** @brief A MONITOR payload with subcommand `sub`. */
static std::vector<uint8_t> monitorCommand(uint32_t channelID,
                                           uint32_t requestID,
                                           uint8_t command)
{
    std::vector<uint8_t> payload(9);
    payload[0] = static_cast<uint8_t>(channelID);
    payload[1] = static_cast<uint8_t>(channelID >> 8);
    payload[2] = static_cast<uint8_t>(channelID >> 16);
    payload[3] = static_cast<uint8_t>(channelID >> 24);
    payload[4] = static_cast<uint8_t>(requestID);
    payload[5] = static_cast<uint8_t>(requestID >> 8);
    payload[6] = static_cast<uint8_t>(requestID >> 16);
    payload[7] = static_cast<uint8_t>(requestID >> 24);
    payload[8] = command;
    return payload;
}

/** @brief A DESTROY_CHANNEL payload. */
static std::vector<uint8_t> destroyChannelPayload(uint32_t clientChannelID,
                                                   uint32_t serverChannelID)
{
    std::vector<uint8_t> payload(8);
    payload[0] = static_cast<uint8_t>(clientChannelID);
    payload[1] = static_cast<uint8_t>(clientChannelID >> 8);
    payload[2] = static_cast<uint8_t>(clientChannelID >> 16);
    payload[3] = static_cast<uint8_t>(clientChannelID >> 24);
    payload[4] = static_cast<uint8_t>(serverChannelID);
    payload[5] = static_cast<uint8_t>(serverChannelID >> 8);
    payload[6] = static_cast<uint8_t>(serverChannelID >> 16);
    payload[7] = static_cast<uint8_t>(serverChannelID >> 24);
    return payload;
}

/** @brief Registrations of `connection` for a channel and request. */
static std::size_t countRegistrations(PVAConnection* connection,
                                     const std::string& pv,
                                     uint32_t requestID)
{
    return PVAConnection::monitorRegistrationCount(connection, pv, requestID);
}

/** @brief Create a channel on the connection. */
static void addChannel(PVAConnection& connection,
                       uint32_t channelID,
                       const std::string& pv,
                       uint32_t requestID)
{
    ChannelContext channel;
    channel.clientChannelID = channelID + 100;
    channel.serverChannelID = channelID;
    channel.channelName = pv;
    channel.monitors[requestID] = false;
    connection.channels[channelID] = channel;
}

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    assert(PVAConnection::monitorRegistrationTotal() == 0);

    PVDatabase database;
    PVRecord record;
    record.name = "TEST:MONITOR";
    record.type = TypeDef(Struct, "epics:nt/NTScalar:1.0");
    record.type.addField(record.type.root(), Float64, "value");
    record.type.assignOffsets();
    assert(record.value.setFloat64("value", 12.5));
    assert(database.add(std::move(record)));

    MonitorDatabaseService service(database);
    MonitorCaptureSocket socketA;
    MonitorCaptureSocket socketB;
    const uint32_t channelA = 0x07050311;
    const uint32_t channelB = 0x07050312;
    const uint32_t requestID = 0x10002000;

    {
        PVAConnection connectionA(&socketA, database, service);
        addChannel(connectionA, channelA, "TEST:MONITOR", requestID);

        assert(connectionA.handleMonitorStart(channelA, requestID));
        assert(countRegistrations(&connectionA, "TEST:MONITOR", requestID) == 1);
        waitForDelivery(connectionA);
        const std::size_t bytesAfterFirstStart = socketA.sentBytes();
        assert(bytesAfterFirstStart > 0); // initial monitor event sent

        // A duplicate START is idempotent: no duplicate registry entry/event.
        assert(connectionA.handleMonitorStart(channelA, requestID));
        assert(countRegistrations(&connectionA, "TEST:MONITOR", requestID) == 1);
        waitForDelivery(connectionA);
        assert(socketA.sentBytes() == bytesAfterFirstStart);

        // STOP must remove the global delivery registration, not only flip a flag.
        std::vector<uint8_t> stop = monitorCommand(channelA, requestID, 0x04);
        assert(connectionA.handleMonitor(stop.data(), stop.size()));
        assert(countRegistrations(&connectionA, "TEST:MONITOR", requestID) == 0);
        assert(connectionA.channels[channelA].monitors[requestID] == false);
        const std::size_t stoppedBytes = socketA.sentBytes();
        publishCurrent(database, "TEST:MONITOR");
        waitForDelivery(connectionA);
        assert(socketA.sentBytes() == stoppedBytes); // stopped monitor receives nothing

        // Restart is allowed, creates exactly one registration, and sends a
        // fresh initial event.
        assert(connectionA.handleMonitorStart(channelA, requestID));
        assert(countRegistrations(&connectionA, "TEST:MONITOR", requestID) == 1);
        waitForDelivery(connectionA);
        assert(socketA.sentBytes() > stoppedBytes);

        // DESTROY removes both per-channel state and global delivery state.
        std::vector<uint8_t> destroy = monitorCommand(channelA, requestID, 0x10);
        assert(connectionA.handleMonitor(destroy.data(), destroy.size()));
        assert(countRegistrations(&connectionA, "TEST:MONITOR", requestID) == 0);
        assert(connectionA.channels[channelA].monitors.count(requestID) == 0);

        // Same PV and request ID on another connection is an independent entry.
        PVAConnection connectionB(&socketB, database, service);
        addChannel(connectionB, channelB, "TEST:MONITOR", requestID);
        assert(connectionB.handleMonitorStart(channelB, requestID));
        assert(countRegistrations(&connectionB, "TEST:MONITOR", requestID) == 1);
        assert(PVAConnection::monitorRegistrationTotal() == 1);
        waitForDelivery(connectionB);
        const std::size_t aBytesAfterDestroy = socketA.sentBytes();
        const std::size_t bBytesBeforePublish = socketB.sentBytes();
        publishCurrent(database, "TEST:MONITOR");
        waitForDelivery(connectionA);
        waitForDelivery(connectionB);
        assert(socketA.sentBytes() == aBytesAfterDestroy); // destroyed A receives nothing
        assert(socketB.sentBytes() > bBytesBeforePublish); // active B receives update

        // Destroying the PVA channel itself must also remove its subscriptions,
        // even if the client omitted MONITOR DESTROY first.
        std::vector<uint8_t> channelDestroy =
            destroyChannelPayload(channelB + 100, channelB);
        assert(connectionB.handleDestroyChannel(channelDestroy.data(),
                                                channelDestroy.size()));
        assert(countRegistrations(&connectionB, "TEST:MONITOR", requestID) == 0);
        const std::size_t bytesAfterChannelDestroy = socketB.sentBytes();
        publishCurrent(database, "TEST:MONITOR");
        waitForDelivery(connectionB);
        assert(socketB.sentBytes() == bytesAfterChannelDestroy);
    }

    // Both connections have now left scope; no stale registrations remain.
    assert(PVAConnection::monitorRegistrationTotal() == 0);
    std::puts("MonitorRegistryTest: PASS (START idempotence, STOP, request/channel DESTROY, disconnect cleanup)");
    return 0;
}
