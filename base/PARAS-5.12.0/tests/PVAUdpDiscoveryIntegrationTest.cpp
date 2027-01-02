// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file PVAUdpDiscoveryIntegrationTest.cpp
 * @brief PVA UDP discovery over real sockets: a search for existing and missing
 *        names answers only the existing ones (with the TCP port actually
 *        open), a server ping (pvlist) answers with no channels, an empty
 *        search without "reply required" gets no answer, and beacons carry the
 *        GUID, TCP port and protocol and decode again.
 */
#include "PVA/PVAUDP.h"
#include "PVA/PVASearchRequest.h"
#include "PVA/PVASearchResponse.h"
#include "PVA/BufferReader.h"
#include "PVA/BufferWriter.h"
#include "PVA/PVABeacon.h"
#include "IOC/IProcessVariable.h"

#include <arpa/inet.h>
#include <cassert>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

/** @brief An IProcessVariable with no PVs. */
class EmptyService : public IProcessVariable
{
public:
    bool get(const std::string&, PVSnapshot&) override { return false; }
    bool put(const std::string&, const PVValue&) override { return false; }
};

/** @brief A free local port of socket type `type`. */
static uint16_t unusedPort(int type)
{
    int fd = ::socket(AF_INET, type, 0);
    assert(fd >= 0);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = 0;
    assert(::bind(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0);
    socklen_t length = sizeof(address);
    assert(::getsockname(fd, reinterpret_cast<sockaddr*>(&address), &length) == 0);
    const uint16_t port = ntohs(address.sin_port);
    ::close(fd);
    return port;
}

/** @brief Add PV `name` to the database. */
static bool addPV(PVDatabase& database, const char* name)
{
    PVRecord record;
    record.name = name;
    record.type = TypeDef(Struct, "epics:nt/NTScalar:1.0");
    record.type.addField(record.type.root(), Float64, "value");
    record.type.assignOffsets();
    return database.add(std::move(record));
}

/** @brief Send a search to the server. */
static bool sendRequest(int fd, uint16_t serverPort,
                        const PVASearchRequest& request)
{
    uint8_t bytes[1500]{};
    BufferWriter writer(bytes, sizeof(bytes));
    if(!request.serialize(writer)) return false;
    sockaddr_in destination{};
    destination.sin_family = AF_INET;
    destination.sin_port = htons(serverPort);
    destination.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    const ssize_t sent = ::sendto(fd, bytes, writer.position(), 0,
        reinterpret_cast<sockaddr*>(&destination), sizeof(destination));
    return sent == static_cast<ssize_t>(writer.position());
}

/** @brief Receive and decode a search response. */
static bool receiveResponse(int fd, PVASearchResponse& response)
{
    uint8_t bytes[1500]{};
    const ssize_t n = ::recv(fd, bytes, sizeof(bytes), 0);
    if(n <= 0) return false;
    BufferReader reader(bytes, static_cast<size_t>(n));
    return response.deserialize(reader);
}

/** @brief A search request with the reply port and names given. */
static PVASearchRequest makeRequest(uint16_t responsePort,
                                    int32_t sequence,
                                    const char* protocol)
{
    PVASearchRequest request;
    request.searchSequenceID = sequence;
    request.setResponsePort(responsePort);
    assert(request.addProtocol(protocol));
    return request;
}

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    PVDatabase database;
    assert(addPV(database, "TEST:AI"));
    assert(addPV(database, "TEST:BI"));
    EmptyService service;
    PVAUDP server(database, service);

    const uint16_t udpPort = unusedPort(SOCK_DGRAM);
    const uint16_t tcpPort = unusedPort(SOCK_STREAM);
    assert(server.open(udpPort));
    assert(server.openTCP(tcpPort));
    // Beacons go to a loopback listener instead of the broadcast address.
    const int beaconListener = ::socket(AF_INET, SOCK_DGRAM, 0);
    assert(beaconListener >= 0);
    sockaddr_in beaconAddress{};
    beaconAddress.sin_family = AF_INET;
    beaconAddress.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    assert(::bind(beaconListener, reinterpret_cast<sockaddr*>(&beaconAddress), sizeof(beaconAddress)) == 0);
    socklen_t beaconLength = sizeof(beaconAddress);
    assert(::getsockname(beaconListener, reinterpret_cast<sockaddr*>(&beaconAddress), &beaconLength) == 0);
    timeval beaconTimeout{};
    beaconTimeout.tv_sec = 3;
    assert(::setsockopt(beaconListener, SOL_SOCKET, SO_RCVTIMEO, &beaconTimeout, sizeof(beaconTimeout)) == 0);
    char beaconPort[16];
    std::snprintf(beaconPort, sizeof(beaconPort), "%u", ntohs(beaconAddress.sin_port));
    ::setenv("EPICS_PVAS_BEACON_ADDR_LIST", "127.0.0.1", 1);
    ::setenv("EPICS_PVAS_BROADCAST_PORT", beaconPort, 1);

    server.run();

    const int client = ::socket(AF_INET, SOCK_DGRAM, 0);
    assert(client >= 0);
    timeval timeout{};
    timeout.tv_usec = 500000;
    assert(::setsockopt(client, SOL_SOCKET, SO_RCVTIMEO,
                        &timeout, sizeof(timeout)) == 0);
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    local.sin_port = 0;
    assert(::bind(client, reinterpret_cast<sockaddr*>(&local), sizeof(local)) == 0);
    socklen_t localLength = sizeof(local);
    assert(::getsockname(client, reinterpret_cast<sockaddr*>(&local), &localLength) == 0);
    const uint16_t clientPort = ntohs(local.sin_port);

    // Existing and missing PVs in one search: only existing channel IDs reply.
    PVASearchRequest mixed = makeRequest(clientPort, 0x123456, "tcp");
    assert(mixed.addChannel(101, "TEST:AI"));
    assert(mixed.addChannel(202, "TEST:MISSING"));
    assert(mixed.addChannel(303, "TEST:BI"));
    assert(sendRequest(client, udpPort, mixed));

    PVASearchResponse response;
    assert(receiveResponse(client, response));
    assert(response.searchSequenceID == 0x123456);
    assert(response.found);
    assert(response.protocol == "tcp");
    assert(response.serverPort == tcpPort);   // the port actually opened
    assert(response.searchInstanceIDs.size() == 2);
    assert(response.searchInstanceIDs[0] == 101);
    assert(response.searchInstanceIDs[1] == 303);
    // The advertised address is ::ffff:0.0.0.0, i.e. "use the reply's source".
    for(int i = 12; i < 16; ++i)
        assert(response.serverAddress[i] == 0);

    // Server-discovery ping (pvlist): no channels, reply required.
    PVASearchRequest ping = makeRequest(clientPort, 0x123460, "tcp");
    ping.flags |= 0x01;
    assert(sendRequest(client, udpPort, ping));
    PVASearchResponse pong;
    assert(receiveResponse(client, pong));
    assert(pong.searchSequenceID == 0x123460);
    assert(pong.searchInstanceIDs.empty());
    assert(pong.serverPort == tcpPort);
    assert(std::memcmp(pong.guid, response.guid, sizeof(pong.guid)) == 0);

    // Without "reply required" an empty search gets no answer.
    PVASearchRequest quiet = makeRequest(clientPort, 0x123461, "tcp");
    quiet.flags &= ~0x01;
    assert(sendRequest(client, udpPort, quiet));
    {
        uint8_t none[1500];
        assert(::recv(client, none, sizeof(none), 0) < 0);
    }

    // A beacon: command 0x00, server GUID, the TCP port, protocol "tcp".
    {
        uint8_t beacon[512];
        const ssize_t n = ::recv(beaconListener, beacon, sizeof(beacon), 0);
        assert(n >= 8 + 12 + 4 + 16 + 2 + 4 + 1);
        assert(beacon[0] == 0xCA && beacon[3] == 0x00);
        assert(std::memcmp(beacon + 8, response.guid, 12) == 0);
        const uint16_t advertised = static_cast<uint16_t>(beacon[8 + 32] | (beacon[8 + 33] << 8));
        assert(advertised == tcpPort);
        assert(beacon[8 + 34] == 3 && std::memcmp(beacon + 8 + 35, "tcp", 3) == 0);

        // The receive-side decoder must agree with the bytes. PVABeacon used
        // to read the port big-endian and reported 54035 for 5075.
        BufferReader reader(beacon, static_cast<size_t>(n));
        PVABeacon decoded;
        assert(decoded.deserialize(reader));
        assert(decoded.tcpPort == tcpPort);
        assert(std::strcmp(decoded.protocol, "tcp") == 0);
        assert(std::memcmp(decoded.guid, response.guid, 12) == 0);
        assert(decoded.addressIsSender());
        assert(decoded.hdr.payloadSize == static_cast<uint32_t>(n - 8));

        // Encode/decode round trip with non-trivial values.
        PVABeacon original;
        for(int i = 0; i < 12; ++i) original.guid[i] = static_cast<uint8_t>(0xA0 + i);
        original.flags = 0x01;
        original.beaconSequence = 200;
        original.changeCount = 0x1234;
        original.serverAddress[15] = 9;
        original.tcpPort = 0xBEEF;
        std::strcpy(original.protocol, "tcp");
        uint8_t encoded[128];
        BufferWriter writer(encoded, sizeof(encoded));
        assert(original.serialize(writer));
        BufferReader again(encoded, writer.position());
        PVABeacon copy;
        assert(copy.deserialize(again));
        assert(copy.flags == 0x01 && copy.beaconSequence == 200 && copy.changeCount == 0x1234);
        assert(copy.tcpPort == 0xBEEF && copy.serverAddress[15] == 9 && !copy.addressIsSender());
        assert(std::memcmp(copy.guid, original.guid, 12) == 0);

        // Truncated beacons are rejected.
        for(size_t cut = 0; cut < writer.position() - 1; ++cut)
        {
            BufferReader shortReader(encoded, cut);
            PVABeacon partial;
            assert(!partial.deserialize(shortReader));
        }

        // Beacons from another server, valid and truncated, reach the server's
        // beacon handler; it must ignore them without replying.
        sockaddr_in serverAddress{};
        serverAddress.sin_family = AF_INET;
        serverAddress.sin_port = htons(udpPort);
        serverAddress.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        assert(::sendto(client, encoded, writer.position(), 0,
                        reinterpret_cast<sockaddr*>(&serverAddress), sizeof(serverAddress)) ==
               static_cast<ssize_t>(writer.position()));
        assert(::sendto(client, encoded, 30, 0,
                        reinterpret_cast<sockaddr*>(&serverAddress), sizeof(serverAddress)) == 30);
        uint8_t none[1500];
        assert(::recv(client, none, sizeof(none), 0) < 0);
    }
    ::close(beaconListener);

    // Unknown-only searches must not produce a false positive response.
    PVASearchRequest missing = makeRequest(clientPort, 0x123457, "tcp");
    assert(missing.addChannel(404, "TEST:NOT_THERE"));
    assert(sendRequest(client, udpPort, missing));
    uint8_t scratch[1500];
    assert(::recv(client, scratch, sizeof(scratch), 0) < 0);
    assert(errno == EAGAIN || errno == EWOULDBLOCK);

    // Unsupported transports are ignored even when the PV exists.
    PVASearchRequest unsupported = makeRequest(clientPort, 0x123458, "tls");
    assert(unsupported.addChannel(505, "TEST:AI"));
    assert(sendRequest(client, udpPort, unsupported));
    assert(::recv(client, scratch, sizeof(scratch), 0) < 0);
    assert(errno == EAGAIN || errno == EWOULDBLOCK);

    // Invalid PVA magic/header is ignored without crashing or replying.
    const uint8_t malformed[8] = {0, 0x02, 0x80, 0x03, 0, 0, 0, 0};
    sockaddr_in destination{};
    destination.sin_family = AF_INET;
    destination.sin_port = htons(udpPort);
    destination.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    assert(::sendto(client, malformed, sizeof(malformed), 0,
        reinterpret_cast<sockaddr*>(&destination), sizeof(destination)) == sizeof(malformed));
    assert(::recv(client, scratch, sizeof(scratch), 0) < 0);
    assert(errno == EAGAIN || errno == EWOULDBLOCK);

    ::close(client);
    server.close();
    std::puts("PVAUdpDiscoveryIntegrationTest: PASS (real UDP search, mixed PVs, negative paths, discovery ping, beacon)");
    return 0;
}
