// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file OSALSocketReceiveForTest.cpp
 * @brief OSAL ITcpSocket::receiveFor() and monotonicMilliseconds(), which
 * StreamDevice ports rely on:
 *   receiveFor  > 0 bytes, 0 when nothing arrives in time (connection still
 *               up), -1 once the peer has closed
 *   monotonicMilliseconds  never goes backwards; a wait is measured right
 */
#include "OSALSocket.h"
#include "OSALTask.h"
#include "OSALTime.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

int failures = 0, checks = 0;

/** @brief Count a check; print it when it fails. */
void check(bool ok, const char* what)
{
    ++checks;
    if(!ok)
    {
        ++failures;
        std::printf("FAIL %s\n", what);
    }
}

} // namespace

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    using namespace pva::osal;

    /* A connected pair over loopback (PARAS_OSAL_TEST_PORT, default 29795). */
    const char* env = std::getenv("PARAS_OSAL_TEST_PORT");
    const uint16_t port = static_cast<uint16_t>(env != 0 ? std::atoi(env) : 29795);
    ITcpSocket* server = createTcpSocket();
    check(server != 0 && server->listen(port, 1), "listen");
    if(server == 0)
        return 1;
    ITcpSocket* client = createTcpSocket();
    check(client->connect("127.0.0.1", port, 1000), "connect");
    ITcpSocket* peer = server->accept();
    check(peer != 0, "accept");
    if(peer == 0)
        return 1;

    uint8_t buf[64];

    /* Nothing sent: 0 after about the timeout, connection still up. */
    const uint64_t t0 = monotonicMilliseconds();
    check(client->receiveFor(buf, sizeof buf, 150) == 0, "nothing arrives: 0");
    const uint64_t waited = monotonicMilliseconds() - t0;
    check(waited >= 140 && waited < 1000, "waited about the timeout (monotonic clock)");
    check(client->receiveFor(buf, sizeof buf, 0) == 0, "timeout 0 with nothing there: 0");

    /* Data: the bytes, at once. */
    const char hello[] = "hello\r\n";
    check(peer->send(reinterpret_cast<const uint8_t*>(hello), 7) == 7, "send");
    int got = 0;
    for(int i = 0; i < 20 && got < 7; ++i)
    {
        const int n = client->receiveFor(buf + got, sizeof buf - static_cast<std::size_t>(got), 100);
        check(n >= 0, "data: no error");
        if(n < 0)
            break;
        got += n;
    }
    check(got == 7 && std::memcmp(buf, hello, 7) == 0, "data received intact");

    /* Peer closes: -1 (not 0, which would mean "no data yet"). */
    peer->close();
    delete peer;
    int n = 0;
    for(int i = 0; i < 20 && n == 0; ++i)
        n = client->receiveFor(buf, sizeof buf, 100);
    check(n == -1, "peer closed: -1");

    /* The clock never runs backwards. */
    uint64_t last = monotonicMilliseconds();
    bool monotonic = true;
    for(int i = 0; i < 1000; ++i)
    {
        const uint64_t now = monotonicMilliseconds();
        monotonic = monotonic && now >= last;
        last = now;
    }
    check(monotonic, "monotonicMilliseconds never decreases");

    client->close();
    delete client;
    server->close();
    delete server;
    std::printf("OSALSocketReceiveForTest: %s (%d checks)\n", failures == 0 ? "PASS" : "FAIL", checks);
    return failures == 0 ? 0 : 1;
}
