// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file FrameTest.cpp
 * @brief Frames sent by many threads at once on one connection are never
 *        interleaved: 1200 threads send a PUT response each over a socket that
 *        takes only 3 bytes per send; every frame must arrive whole (header
 *        0xCA 0x02, size 6) and every request id exactly once.
 */
#include "PVA/PVAConnection.h"
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <mutex>
#include <set>
#include <thread>
#include <vector>
#include <cstdio>

/** @brief An ITcpSocket that serves scripted input and keeps the output. */
class TestSocket : public pva::osal::ITcpSocket
{
public:
    std::vector<uint8_t> bytes;
    std::mutex mutex;
    bool listen(uint16_t, int) override { return true; }
    pva::osal::ITcpSocket* accept() override { return nullptr; }
    int send(const uint8_t* data, std::size_t size) override {
        std::lock_guard<std::mutex> lock(mutex);
        const std::size_t n = std::min<std::size_t>(size, 3); // force partial sends
        bytes.insert(bytes.end(), data, data + n);
        return static_cast<int>(n);
    }
    int receive(uint8_t*, std::size_t) override { return -1; }
    void setReceiveTimeoutSeconds(int) override {}
    void setSendTimeoutMilliseconds(int) override {}
    void shutdown() override {}
    void close() override {}
};
/** @brief An IProcessVariable with no PVs. */
class TestService : public IProcessVariable
{
public:
    bool get(const std::string&, PVSnapshot&) override { return false; }
    bool put(const std::string&, const PVValue&) override { return false; }
};
/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    TestSocket socket;
    TestService service;
    PVDatabase db;
    PVAConnection connection(&socket, db, service);
    const unsigned count = 1200;
    std::vector<std::thread> workers;
    for(unsigned i=0; i<count; ++i)
        workers.emplace_back([&connection, i]() { assert(connection.sendPutResponse(i+1, true)); });
    for(auto& worker : workers) worker.join();
    assert(socket.bytes.size() == count * 14u);
    std::set<uint32_t> ids;
    for(std::size_t pos=0; pos<socket.bytes.size(); pos+=14) {
        const uint8_t* f = &socket.bytes[pos];
        assert(f[0] == 0xCA && f[1] == 0x02);
        assert(f[4] == 6 && f[5] == 0 && f[6] == 0 && f[7] == 0);
        uint32_t id = uint32_t(f[8]) | (uint32_t(f[9])<<8) |
                      (uint32_t(f[10])<<16) | (uint32_t(f[11])<<24);
        assert(f[12] == 0x00 && f[13] == 0xFF);
        assert(ids.insert(id).second);
    }
    assert(ids.size() == count);
    std::puts("FrameTest: PASS (1200 complete, non-interleaved frames)");
    return 0;
}
