// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ClientCATest.cpp
 * @brief PARAS client core, CA provider, against a running PARAS CA server with
 *        tests/db/ca_e2e.db (started by tests/client_ca_test.py, which also
 *        restarts the server once: the test prints "RESTART" and waits for a
 *        line on stdin).
 */
#include "ParasClient.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace paras::client;

static int failures = 0;
#define CHECK(cond) do { if(!(cond)) { ++failures; \
    std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); std::fflush(stdout); } } while(0)

/**
 * @brief Poll `condition` until it is true or the time is up.
 *
 * @return true when it became true
 */
template<typename F>
static bool waitFor(F condition, double seconds)
{
    const auto end = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
    while(std::chrono::steady_clock::now() < end)
    {
        if(condition())
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return condition();
}

/** @brief A blocking get, for the test. */
static bool getNow(const std::shared_ptr<Channel>& ch, Data& out, Status* status = 0)
{
    std::mutex m;
    bool done = false;
    Status st;
    ch->get([&](const Status& s, const Data& d) { std::lock_guard<std::mutex> l(m); st = s; out = d; done = true; });
    const bool ok = waitFor([&]() { std::lock_guard<std::mutex> l(m); return done; }, 3.0);
    if(status) *status = st;
    return ok && st.ok;
}

static bool putNow(const std::shared_ptr<Channel>& ch, const Value& v, Status* status = 0)
{
    std::mutex m;
    bool done = false;
    Status st;
    if(!ch->put(v, [&](const Status& s) { std::lock_guard<std::mutex> l(m); st = s; done = true; }))
        return false;
    const bool ok = waitFor([&]() { std::lock_guard<std::mutex> l(m); return done; }, 3.0);
    if(status) *status = st;
    return ok && st.ok;
}

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    Context ctx;   // EPICS_CA_ADDR_LIST / EPICS_CA_SERVER_PORT from the harness

    /* ---- connect and metadata ---- */
    auto ao = ctx.channel("LIM:AO");
    std::atomic<int> ups(0), downs(0);
    ao->onConnection([&](bool up) { (up ? ups : downs)++; });
    CHECK(waitFor([&]() { return ao->connected(); }, 3.0));
    CHECK(ups == 1);
    CHECK(ao->nativeType() == "DBF_DOUBLE" && ao->elementCount() == 1 && ao->writable());
    const Display d = ao->display();
    CHECK(d.units == "V" && d.precision == 2);
    CHECK(d.lowDisplay == -10 && d.highDisplay == 10);
    CHECK(d.lowControl == -8 && d.highControl == 8);
    CHECK(d.lowAlarm == -9.5 && d.lowWarning == -7.5 && d.highWarning == 7.5 && d.highAlarm == 9.5);

    /* ---- get, put with callback, DRVH clamp ---- */
    Data data;
    CHECK(getNow(ao, data) && data.value.toDouble() == 5.25 && data.display.units == "V");
    CHECK(data.time.secondsPastEpoch == 0);           // never processed: no time stamp yet
    CHECK(putNow(ao, Value(3.5)) && getNow(ao, data) && data.value.toDouble() == 3.5);
    CHECK(data.time.secondsPastEpoch > 1600000000);   // processed: POSIX seconds (2020+)
    CHECK(putNow(ao, Value(10.0)) && getNow(ao, data) && data.value.toDouble() == 8.0);
    CHECK(data.alarm.severity == 1 && data.alarm.message == "HIGH");   // 8 > HIGH 7.5

    /* ---- enum, string, array, field channel ---- */
    auto bo = ctx.channel("CA:BO");
    auto so = ctx.channel("CA:SO");
    auto wf = ctx.channel("CA:WF");
    auto egu = ctx.channel("LIM:AO.EGU");
    CHECK(waitFor([&]() { return bo->connected() && so->connected() && wf->connected() && egu->connected(); }, 3.0));
    CHECK(bo->display().enumStrings == std::vector<std::string>({"Closed", "Open"}));
    CHECK(putNow(bo, Value::enumIndex(1)) && getNow(bo, data) && data.value.toString() == "Open"
          && data.value.index() == 1);
    CHECK(putNow(bo, Value("Closed")) && getNow(bo, data) && data.value.index() == 0);
    CHECK(getNow(so, data) && data.value.kind() == Value::STRING);
    CHECK(putNow(so, Value("from client")) && getNow(so, data) && data.value.toString() == "from client");
    CHECK(putNow(wf, Value(std::vector<double>({1.5, 2.5, 3.5}))) && getNow(wf, data)
          && data.value.numbers() == std::vector<double>({1.5, 2.5, 3.5}));
    CHECK(getNow(egu, data) && data.value.toString() == "V");
    Status st;
    CHECK(!putNow(egu, Value("A"), &st) && !st.ok);   // field channels are read-only

    /* ---- monitors ---- */
    auto scanned = ctx.channel("CA:SCANNED");
    std::atomic<int> scans(0);
    std::atomic<bool> timeOrdered(true);
    double last = 0;
    auto subScan = scanned->monitor(kEventValue | kEventAlarm, [&](const Data& u)
    {
        const double t = u.time.toDouble();
        if(t < last) timeOrdered = false;
        last = t;
        ++scans;
    });
    CHECK(waitFor([&]() { return scans >= 6; }, 2.0));   // 10 Hz, MDEL -1
    CHECK(timeOrdered);
    subScan->cancel();
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    const int after = scans;
    std::this_thread::sleep_for(std::chrono::milliseconds(400));
    CHECK(scans == after);   // cancelled: no more updates

    std::vector<double> seen;
    std::mutex seenMutex;
    auto subAo = ao->monitor(kEventValue, [&](const Data& u)
    {
        std::lock_guard<std::mutex> l(seenMutex);
        seen.push_back(u.value.toDouble());
    });
    CHECK(waitFor([&]() { std::lock_guard<std::mutex> l(seenMutex); return seen.size() == 1; }, 2.0));
    putNow(ao, Value(1.25));
    putNow(ao, Value(1.25));   // unchanged: no event (MDEL 0)
    putNow(ao, Value(2.0));
    CHECK(waitFor([&]() { std::lock_guard<std::mutex> l(seenMutex); return seen.size() >= 3; }, 2.0));
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    {
        std::lock_guard<std::mutex> l(seenMutex);
        CHECK(seen.size() == 3 && seen[1] == 1.25 && seen[2] == 2.0);
    }

    /* ---- a PV that does not exist ---- */
    auto missing = ctx.channel("NO:SUCH:PV");
    std::this_thread::sleep_for(std::chrono::milliseconds(1000));
    CHECK(!missing->connected());
    Status ms;
    CHECK(!getNow(missing, data, &ms) && !ms.ok);

    /* ---- many channels at once ---- */
    const char* names[] = { "LIM:AI", "LIM:LI", "LIM:LO", "CA:BI", "CA:ALARM", "CA:DEADBAND",
                            "CA:FL_SRC", "CA:FL_DST", "CA:SI", "LNK:CALC", "MBB:MBBI", "CNV:AI_SLOPE" };
    std::vector<std::shared_ptr<Channel> > many;
    for(const char* n : names)
        many.push_back(ctx.channel(n));
    CHECK(waitFor([&]() { for(auto& c : many) if(!c->connected()) return false; return true; }, 3.0));

    /* ---- reconnect after a server restart ---- */
    std::atomic<int> monitorAfter(0);
    auto subResume = ctx.channel("CA:SCANNED")->monitor(kEventValue, [&](const Data&) { ++monitorAfter; });
    CHECK(waitFor([&]() { return monitorAfter > 0; }, 2.0));
    std::printf("RESTART\n");
    std::fflush(stdout);
    std::string line;
    std::getline(std::cin, line);   // the harness restarted the server
    CHECK(waitFor([&]() { return downs >= 1; }, 5.0));                 // saw the disconnect
    CHECK(waitFor([&]() { return ao->connected() && ups >= 2; }, 10.0)); // and reconnected
    monitorAfter = 0;
    CHECK(waitFor([&]() { return monitorAfter >= 3; }, 5.0));           // monitor re-established
    CHECK(getNow(ao, data) && data.value.toDouble() == 5.25);           // the restarted IOC's value

    ctx.close();
    if(failures)
    {
        std::printf("ClientCATest: FAIL (%d)\n", failures);
        return 1;
    }
    std::printf("ClientCATest: PASS (connect, metadata, get, put-callback, enum/string/array/field, "
                "monitors, cancel, missing PV, 13 channels, reconnect after server restart)\n");
    return 0;
}
