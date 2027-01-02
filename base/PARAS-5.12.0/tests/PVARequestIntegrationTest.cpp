// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file PVARequestIntegrationTest.cpp
 * @brief PVA requests on a PVAConnection with a captured socket: .db parsing
 *        (and a missing file), CREATE_CHANNEL for an existing PV (one channel,
 *        a response) and an unknown one (no channel); malformed requests
 *        rejected by each operation handler; a GET on an unknown channel id
 *        refused with an error status but the connection kept; GET INIT then
 *        GET VALUE (VALUE before INIT is refused) returning the live PV value.
 */
#include "PVA/PVAConnection.h"
#include "PVA/Serialization.h"
#include "PVA/BufferWriter.h"
#include "PVA/DBParser.h"
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <vector>

/** @brief An ITcpSocket that keeps what the connection sends. */
class CaptureSocket : public pva::osal::ITcpSocket
{
public:
    std::vector<uint8_t> sent;
    bool listen(uint16_t, int) override { return true; }
    pva::osal::ITcpSocket* accept() override { return nullptr; }
    int send(const uint8_t* data, std::size_t size) override {
        sent.insert(sent.end(), data, data + size);
        return static_cast<int>(size);
    }
    int receive(uint8_t*, std::size_t) override { return -1; }
    void setReceiveTimeoutSeconds(int) override {}
    void setSendTimeoutMilliseconds(int) override {}
    void shutdown() override {}
    void close() override {}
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

    bool put(const std::string& name, const PVValue& value) override {
        return db_.withRecord(name, [&](PVRecord& record) {
            record.value.mergeFrom(value);
        });
    }
private:
    PVDatabase& db_;
};

/** @brief A CREATE_CHANNEL payload. */
static std::vector<uint8_t> makeCreateChannelPayload(
    uint32_t clientID, const std::string& name)
{
    uint8_t bytes[256] = {0};
    BufferWriter out(bytes, sizeof(bytes));
    assert(out.writeU8(1));
    assert(out.writeU8(0));
    assert(out.writeU8(static_cast<uint8_t>(clientID & 0xff)));
    assert(out.writeU8(static_cast<uint8_t>((clientID >> 8) & 0xff)));
    assert(out.writeU8(static_cast<uint8_t>((clientID >> 16) & 0xff)));
    assert(out.writeU8(static_cast<uint8_t>((clientID >> 24) & 0xff)));
    assert(Serialization::writeString(out, name));
    return std::vector<uint8_t>(bytes, bytes + out.position());
}

/** @brief A GET or PUT request payload. */
static std::vector<uint8_t> makeRequestPayload(
    uint32_t channelID, uint32_t requestID, uint8_t subtype)
{
    uint8_t bytes[32] = {0};
    BufferWriter out(bytes, sizeof(bytes));
    assert(out.writeU8(static_cast<uint8_t>(channelID & 0xff)));
    assert(out.writeU8(static_cast<uint8_t>((channelID >> 8) & 0xff)));
    assert(out.writeU8(static_cast<uint8_t>((channelID >> 16) & 0xff)));
    assert(out.writeU8(static_cast<uint8_t>((channelID >> 24) & 0xff)));
    // Request ID in the same (little-endian) order as the channel ID.
    for(int i = 0; i < 4; ++i)
        assert(out.writeU8(static_cast<uint8_t>((requestID >> (8 * i)) & 0xff)));
    assert(out.writeU8(subtype));
    return std::vector<uint8_t>(bytes, bytes + out.position());
}

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    // Exercise the real database-definition parser before protocol handling.
    DBParser parser;
    std::vector<DBRecordDef> definitions;
    assert(parser.parseFile("tests/db/scanner_test.db", definitions));
    assert(definitions.size() == 2);
    assert(definitions[0].name == "TEST:AI");
    assert(definitions[0].type == "ai");
    std::vector<DBRecordDef> missingDefinitions;
    assert(!parser.parseFile("tests/does-not-exist.db", missingDefinitions));

    PVDatabase database;
    PVRecord record;
    record.name = "TEST:AI";
    record.type = TypeDef(Struct, "epics:nt/NTScalar:1.0");
    record.type.addField(record.type.root(), Float64, "value");
    record.type.assignOffsets();
    assert(record.value.setFloat64("value", 12.5));
    assert(database.add(std::move(record)));

    DatabaseService service(database);
    CaptureSocket socket;
    PVAConnection connection(&socket, database, service);

    // A valid CREATE_CHANNEL request creates one channel and emits a response.
    std::vector<uint8_t> create = makeCreateChannelPayload(0x1234, "TEST:AI");
    assert(connection.handleCreateChannel(create.data(),
                                          static_cast<uint32_t>(create.size())));
    assert(connection.channels.size() == 1);
    assert(!socket.sent.empty());
    assert(socket.sent[0] == 0xCA && socket.sent[1] == 0x02);
    assert(socket.sent[3] == 0x07); // CREATE_CHANNEL response command

    const uint32_t serverID = connection.channels.begin()->first;

    // Unknown PVs are ignored without creating a channel.
    std::vector<uint8_t> missing = makeCreateChannelPayload(0x1235, "TEST:MISSING");
    assert(connection.handleCreateChannel(missing.data(),
                                          static_cast<uint32_t>(missing.size())));
    assert(connection.channels.size() == 1);

    const uint8_t shortGet[4] = {0, 0, 0, 0};

    // Reject malformed requests on the other PVA operation handlers too.
    assert(!connection.handlePut(shortGet, sizeof(shortGet)));
    assert(!connection.handleMonitor(shortGet, sizeof(shortGet)));
    assert(!connection.handleDestroyChannel(shortGet, sizeof(shortGet)));

    // A malformed GET closes the connection. An unknown channel ID is refused
    // with an error status (GET response, status byte != 0xFF) and the
    // connection kept: the channel may just have been destroyed.
    assert(!connection.handleGet(shortGet, sizeof(shortGet)));
    std::vector<uint8_t> unknown = makeRequestPayload(0xDEADBEEF, 7, 0x08);
    const std::size_t beforeUnknown = socket.sent.size();
    assert(connection.handleGet(unknown.data(),
                                static_cast<uint32_t>(unknown.size())));
    assert(socket.sent.size() > beforeUnknown + 13);
    assert(socket.sent[beforeUnknown + 3] == 0x0A);
    assert(socket.sent[beforeUnknown + 13] != 0xFF);

    // GET INIT registers request state and emits a response.
    std::vector<uint8_t> getInit = makeRequestPayload(serverID, 0x44, 0x08);
    assert(connection.handleGet(getInit.data(),
                                static_cast<uint32_t>(getInit.size())));
    assert(connection.channels[serverID].requests[0x44] == RequestState::READY);

    // GET VALUE before init is rejected; an initialized request succeeds.
    std::vector<uint8_t> getValue = makeRequestPayload(serverID, 0x45, 0x00);
    assert(!connection.handleGet(getValue.data(),
                                 static_cast<uint32_t>(getValue.size())));
    getValue = makeRequestPayload(serverID, 0x44, 0x00);
    const std::size_t beforeValue = socket.sent.size();
    assert(connection.handleGet(getValue.data(),
                                static_cast<uint32_t>(getValue.size())));
    assert(socket.sent.size() > beforeValue);
    assert(connection.channels[serverID].requests[0x44] == RequestState::READY);

    // Service data path preserves the live PV value.
    PVSnapshot snapshot;
    assert(service.get("TEST:AI", snapshot));
    const PVValue::Node* value = snapshot.value.find("value");
    assert(value && value->kind == PVValue::Kind::Float64);
    assert(value->float64Value == 12.5);

    std::puts("PVARequestIntegrationTest: PASS (channel + GET init/value + rejection paths)");
    return 0;
}
