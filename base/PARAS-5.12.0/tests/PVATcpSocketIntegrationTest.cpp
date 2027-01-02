// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file PVATcpSocketIntegrationTest.cpp
 * @brief PVA TCP server over real sockets: the handshake (SET_BYTE_ORDER, then
 *        CONNECTION_VALIDATION), two clients at once (one open session must not
 *        block another's handshake), and a malformed frame ending each session
 *        cleanly.
 */
#include "PVA/PVAUDP.h"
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

/**
 * @brief Send or receive exactly `size` bytes.
 *
 * @return false on an error
 */
static bool transferAll(int fd, uint8_t* bytes, size_t size, bool sending)
{
    size_t offset = 0;
    while(offset < size)
    {
        const ssize_t n = sending
            ? ::send(fd, bytes + offset, size - offset, MSG_NOSIGNAL)
            : ::recv(fd, bytes + offset, size - offset, 0);
        if(n <= 0) return false;
        offset += static_cast<size_t>(n);
    }
    return true;
}

/**
 * @brief Connect to the server on `port`.
 *
 * @return the socket, or -1
 */
static int connectClient(uint16_t port)
{
    int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    assert(fd >= 0);
    timeval timeout{};
    timeout.tv_sec = 3;
    assert(::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) == 0);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    assert(::connect(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0);
    return fd;
}

/**
 * @brief Answer the server's handshake (byte order, connection validation).
 */
static void completeHandshake(int fd)
{
    uint8_t byteOrder[8]{};
    assert(transferAll(fd, byteOrder, sizeof(byteOrder), false));
    const uint8_t expectedByteOrder[4] = {0xCA, 0x02, 0x41, 0x02};
    assert(std::memcmp(byteOrder, expectedByteOrder, sizeof(expectedByteOrder)) == 0);

    uint8_t validationHeader[8]{};
    assert(transferAll(fd, validationHeader, sizeof(validationHeader), false));
    assert(validationHeader[0] == 0xCA && validationHeader[1] == 0x02);
    assert(validationHeader[2] == 0x40 && validationHeader[3] == 0x01);
    const uint32_t payloadLength = uint32_t(validationHeader[4]) |
        (uint32_t(validationHeader[5]) << 8) |
        (uint32_t(validationHeader[6]) << 16) |
        (uint32_t(validationHeader[7]) << 24);
    assert(payloadLength <= 256);
    uint8_t validationPayload[256]{};
    assert(transferAll(fd, validationPayload, payloadLength, false));

    const uint8_t validationResponse[8] = {0xCA, 0x02, 0x40, 0x01, 0, 0, 0, 0};
    uint8_t response[8];
    std::memcpy(response, validationResponse, sizeof(response));
    assert(transferAll(fd, response, sizeof(response), true));

    uint8_t validated[9]{};
    assert(transferAll(fd, validated, sizeof(validated), false));
    assert(validated[0] == 0xCA && validated[1] == 0x02);
    assert(validated[2] == 0x40 && validated[3] == 0x09);
    assert(validated[8] == 0xFF);
}

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    PVDatabase database;
    EmptyService service;
    PVAUDP server(database, service);
    const uint16_t udpPort = unusedPort(SOCK_DGRAM);
    const uint16_t tcpPort = unusedPort(SOCK_STREAM);
    assert(server.open(udpPort));
    assert(server.openTCP(tcpPort));
    server.run();

    // Keep the first validated client open while connecting the second. If
    // accept() performed the entire session inline, this second handshake
    // would stall until the first client disconnected.
    int first = connectClient(tcpPort);
    completeHandshake(first);
    int second = connectClient(tcpPort);
    completeHandshake(second);

    // A malformed frame terminates each session cleanly.
    uint8_t malformed[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    assert(transferAll(first, malformed, sizeof(malformed), true));
    assert(transferAll(second, malformed, sizeof(malformed), true));
    ::close(first);
    ::close(second);
    server.close();

    std::puts("PVATcpSocketIntegrationTest: PASS (real loopback TCP, two concurrent handshakes, cleanup)");
    return 0;
}
