// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ClientPVATest.cpp
 * @brief PARAS client core, pvAccess provider, against a running PARAS CA+PVA
 *        server with tests/db/ca_e2e.db and tests/db/group_llrf.db (started by
 *        tests/client_pva_test.py, which also restarts the server once: the
 *        test prints "RESTART" and waits for a line on stdin).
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

static bool putFieldsNow(const std::shared_ptr<Channel>& ch, const std::vector<std::pair<std::string, Value> >& f,
                         Status* status = 0)
{
    std::mutex m;
    bool done = false;
    Status st;
    if(!ch->putFields(f, [&](const Status& s) { std::lock_guard<std::mutex> l(m); st = s; done = true; }))
        return false;
    const bool ok = waitFor([&]() { std::lock_guard<std::mutex> l(m); return done; }, 3.0);
    if(status) *status = st;
    return ok && st.ok;
}

static bool rpcNow(const std::shared_ptr<Channel>& ch, const Structure& args, Structure& out, Status* status = 0)
{
    std::mutex m;
    bool done = false;
    Status st;
    ch->rpc(args, [&](const Status& s, const Structure& r) { std::lock_guard<std::mutex> l(m); st = s; out = r; done = true; });
    const bool ok = waitFor([&]() { std::lock_guard<std::mutex> l(m); return done; }, 3.0);
    if(status) *status = st;
    return ok && st.ok;
}

/** @brief Collects monitor updates. */
struct Collector
{
    std::mutex m;
    std::vector<Data> updates;
    /** @brief A monitor callback that records every update. */
    MonitorCallback callback()
    {
        return [this](const Data& d) { std::lock_guard<std::mutex> l(m); updates.push_back(d); };
    }
    /** @brief Count one more `what` (thread-safe). */
    std::size_t count() { std::lock_guard<std::mutex> l(m); return updates.size(); }
    /** @brief The last update (empty Data when none). */
    Data last() { std::lock_guard<std::mutex> l(m); return updates.empty() ? Data() : updates.back(); }
    bool waitValue(double v, double seconds = 3.0)
    {
        return waitFor([&]() { std::lock_guard<std::mutex> l(m);
                               return !updates.empty() && std::fabs(updates.back().value.toDouble() - v) < 1e-9; }, seconds);
    }
};

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    Context ctx;

    // ---- connection, type and metadata ------------------------------------
    std::shared_ptr<Channel> ao = ctx.channel("pva://XP:AO");
    std::atomic<int> ups(0), downs(0);
    ao->onConnection([&](bool up) { if(up) ++ups; else ++downs; });
    CHECK(waitFor([&]() { return ao->connected(); }, 5.0));
    CHECK(ups.load() == 1);
    CHECK(ao->protocol() == "pva");
    CHECK(ao->nativeType() == "double");
    CHECK(ao->elementCount() == 1);

    // ---- get and put ------------------------------------------------------
    Data d;
    CHECK(getNow(ao, d));
    CHECK(d.structure.typeId() == "epics:nt/NTScalar:1.0");
    CHECK(d.structure.has("alarm.severity"));
    CHECK(putNow(ao, Value(12.5)));
    CHECK(getNow(ao, d) && d.value.toDouble() == 12.5);
    CHECK(d.time.secondsPastEpoch > 1600000000);          // processed: a POSIX time
    CHECK(d.structure.value("value").toDouble() == 12.5);
    CHECK(d.structure.toJson().find("\"value\":12.5") != std::string::npos);
    CHECK(putNow(ao, Value("7.25")));                     // text into a number
    CHECK(getNow(ao, d) && d.value.toDouble() == 7.25);

    // ---- enum: by choice name and by index; alarm from the state ----------
    std::shared_ptr<Channel> mbbo = ctx.channel("pva://MBB:MBBO");
    CHECK(waitFor([&]() { return mbbo->connected(); }, 5.0));
    CHECK(mbbo->nativeType() == "enum_t");
    CHECK(mbbo->display().enumStrings.size() >= 3 && mbbo->display().enumStrings[2] == "High");
    CHECK(putNow(mbbo, Value("Low")));
    CHECK(getNow(mbbo, d) && d.value.kind() == Value::ENUM && d.value.index() == 1 && d.value.toString() == "Low");
    CHECK(putNow(mbbo, Value(2)));
    CHECK(getNow(mbbo, d) && d.value.index() == 2 && d.alarm.severity == 1);   // TWSV MINOR
    Status bad;
    CHECK(!putNow(mbbo, Value("Medium"), &bad));
    CHECK(!bad.ok && bad.message.find("Medium") != std::string::npos);

    // ---- string and array ---------------------------------------------------
    std::shared_ptr<Channel> so = ctx.channel("pva://CA:SO");
    std::shared_ptr<Channel> wf = ctx.channel("pva://CA:WF");
    CHECK(waitFor([&]() { return so->connected() && wf->connected(); }, 5.0));
    CHECK(so->nativeType() == "string");
    CHECK(putNow(so, Value("pvAccess from PARAS")));
    CHECK(getNow(so, d) && d.value.toString() == "pvAccess from PARAS");
    CHECK(wf->nativeType() == "double[]");
    const std::vector<double> arr = { 1.5, 2.5, 3.5, 4.5 };
    CHECK(putNow(wf, Value(arr)));
    CHECK(getNow(wf, d) && d.value.numbers() == arr);
    CHECK(d.structure.toJson().find("[1.5,2.5,3.5,4.5]") != std::string::npos);

    // ---- monitors: initial update, changes, cancel ----------------------------
    Collector mon;
    std::shared_ptr<Subscription> sub = ao->monitor(kEventValue | kEventAlarm, mon.callback());
    CHECK(mon.waitValue(7.25));
    for(int i = 1; i <= 5; ++i)
    {
        CHECK(putNow(ao, Value(100.0 + i)));
        CHECK(mon.waitValue(100.0 + i));
    }
    const Data last = mon.last();
    CHECK(last.structure.has("display.units") && last.time.secondsPastEpoch > 1600000000);
    sub->cancel();
    const std::size_t before = mon.count();
    CHECK(putNow(ao, Value(999.0)));
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    CHECK(mon.count() == before);

    // ---- group PV: any structure, partial updates merged ------------------------
    std::shared_ptr<Channel> group = ctx.channel("pva://LLRF:CAV1");
    std::shared_ptr<Channel> fpwr = ctx.channel("pva://LLRF:CAV1:FPWR");
    CHECK(waitFor([&]() { return group->connected() && fpwr->connected(); }, 5.0));
    CHECK(getNow(group, d));
    CHECK(d.structure.typeId() == "llrf:cavity");
    CHECK(d.structure.has("measurement.FPWR") && d.structure.typeName("measurement.FPWR") == "double");
    CHECK(d.structure.typeId("measurement.RPWR") == "epics:nt/NTScalar:1.0");
    CHECK(d.value.empty());                                // no top-level value
    Collector gmon;
    std::shared_ptr<Subscription> gsub = group->monitor(kEventValue, gmon.callback());
    CHECK(waitFor([&]() { return gmon.count() >= 1; }, 3.0));
    CHECK(putNow(fpwr, Value(42.0)));
    CHECK(waitFor([&]() { return gmon.last().structure.value("measurement.FPWR").toDouble() == 42.0; }, 3.0));
    CHECK(gmon.last().structure.has("measurement.RPWR.alarm.severity"));   // kept from earlier updates
    Status gs;
    CHECK(!putNow(group, Value(1.0), &gs) && !gs.ok);

    // ---- several group leaves in ONE put (two-key steering: {x, y}) ----------
    // Given out of structure order on purpose: the client sends them in order.
    CHECK(putFieldsNow(group, { { "control.LOOP_PH_SHIFT.setpoint", Value(33.0) },
                                { "feedback.PHASEFB.index", Value(1) } }));
    std::shared_ptr<Channel> phsp = ctx.channel("pva://LLRF:CAV1:LOOP_PH_SHIFT:SP");
    std::shared_ptr<Channel> phfb = ctx.channel("pva://LLRF:CAV1:PHASEFB");
    CHECK(waitFor([&]() { return phsp->connected() && phfb->connected(); }, 5.0));
    CHECK(getNow(phsp, d) && d.value.toDouble() == 33.0);
    CHECK(getNow(phfb, d) && d.value.index() == 1);
    CHECK(waitFor([&]() { return gmon.last().structure.value("control.LOOP_PH_SHIFT.readback").toDouble() == 33.0; }, 3.0));
    CHECK(!putFieldsNow(group, { { "control.NOSUCH", Value(1.0) } }, &gs) && !gs.ok &&
          gs.message.find("control.NOSUCH") != std::string::npos);
    CHECK(!putFieldsNow(group, { { "feedback.PHASEFB.index", Value(0) }, { "feedback.PHASEFB.index", Value(1) } }, &gs) &&
          !gs.ok);
    CHECK(!group->putFields({}));
    std::shared_ptr<Channel> caFpwr = ctx.channel("ca://LLRF:CAV1:FPWR");
    CHECK(waitFor([&]() { return caFpwr->connected(); }, 5.0));
    CHECK(!caFpwr->putFields({ { "value", Value(1.0) } }));   // CA: one value per channel
    gsub->cancel();

    // ---- RPC: a registered service, as pvcall PARAS:DEMO:ADD a=2 b=3.5 ----------
    std::shared_ptr<Channel> adder = ctx.channel("pva://PARAS:DEMO:ADD");
    CHECK(waitFor([&]() { return adder->connected(); }, 5.0));
    Structure result;
    Status rs;
    Structure args = Structure::create("epics:nt/NTURI:1.0");
    args.set("scheme", Value("pva")).set("path", Value("PARAS:DEMO:ADD"))
        .set("query.a", Value("2")).set("query.b", Value("3.5"));
    CHECK(rpcNow(adder, args, result, &rs));
    CHECK(result.value("value").toDouble() == 5.5);
    CHECK(result.toJson().find("\"value\":5.5") != std::string::npos);
    Structure wrong = args;
    wrong.set("query.b", Value("three"));                  // copy on write: args unchanged
    CHECK(!rpcNow(adder, wrong, result, &rs) && rs.message.find("numbers") != std::string::npos);
    CHECK(args.value("query.b").toString() == "3.5");
    Data none;
    Status gs2;
    CHECK(!getNow(adder, none, &gs2) && gs2.message.find("RPC") != std::string::npos);   // refused, not dropped
    CHECK(adder->connected() && ao->connected());
    std::shared_ptr<Channel> notRpc = ctx.channel("ca://XP:AO");
    Status ns;
    notRpc->rpc(Structure(), [&](const Status& s, const Structure&) { ns = s; });
    CHECK(!ns.ok);

    // ---- CA and PVA on the same record --------------------------------------------
    CHECK(waitFor([&]() { return notRpc->connected(); }, 5.0));
    CHECK(putNow(notRpc, Value(55.5)));
    CHECK(getNow(ao, d) && d.value.toDouble() == 55.5);
    CHECK(notRpc->protocol() == "ca");

    // ---- missing PV, default provider, many channels -------------------------------
    std::shared_ptr<Channel> missing = ctx.channel("pva://NO:SUCH:PV");
    std::this_thread::sleep_for(std::chrono::milliseconds(1500));
    CHECK(!missing->connected());
    Data md;
    Status ms;
    CHECK(!getNow(missing, md, &ms) && !ms.ok);

    Config pvaDefault = Config::fromEnvironment();
    pvaDefault.defaultProvider = "pva";
    Context ctx2(pvaDefault);
    std::shared_ptr<Channel> plain = ctx2.channel("XP:AO");
    CHECK(waitFor([&]() { return plain->connected(); }, 5.0) && plain->protocol() == "pva");

    const char* names[] = { "CA:BO", "CA:BI", "CA:ALARM", "CA:SI", "CNV:AO", "CNV:LO", "MBB:MBBI",
                            "MBB:MBBID", "MBB:MBBOD", "LNK:SRC", "LNK:CALC", "LNK:AI", "LLRF:CAV1:LOCK" };
    std::vector<std::shared_ptr<Channel> > many;
    for(const char* n : names)
        many.push_back(ctx.channel(std::string("pva://") + n));
    CHECK(waitFor([&]() { for(auto& c : many) if(!c->connected()) return false; return true; }, 5.0));
    for(auto& c : many)
        CHECK(getNow(c, d));

    // ---- a quiet connection stays up ---------------------------------------------------
    /* Nothing changes for 70 s: the server probes the idle connection (ECHO after
     * 15 s, closed after about 60 s unanswered). The client must answer. */
    {
        const int downsBefore = downs.load();
        std::this_thread::sleep_for(std::chrono::seconds(70));
        CHECK(downs.load() == downsBefore);
        CHECK(ao->connected());
        CHECK(getNow(ao, d));
    }

    // ---- reconnect after a server restart -------------------------------------------
    Collector rmon;
    std::shared_ptr<Subscription> rsub = ao->monitor(kEventValue, rmon.callback());
    CHECK(waitFor([&]() { return rmon.count() >= 1; }, 3.0));
    std::printf("RESTART\n");
    std::fflush(stdout);
    std::string line;
    std::getline(std::cin, line);
    CHECK(waitFor([&]() { return downs.load() >= 1; }, 10.0));
    CHECK(waitFor([&]() { return ao->connected(); }, 15.0));
    CHECK(ups.load() >= 2);
    CHECK(putNow(ao, Value(77.0)));
    CHECK(rmon.waitValue(77.0, 5.0));                      // the monitor came back by itself
    rsub->cancel();

    ao->close();
    CHECK(!ao->connected());
    ctx.close();
    ctx2.close();

    if(failures == 0)
        std::printf("ClientPVATest: PASS (connect, type, get, put, enum by name and index, string, array, "
                    "monitors, cancel, group PV with partial updates and multi-field put, RPC, CA and PVA together, missing PV, "
                    "default provider, %zu channels, quiet connection kept 70 s, reconnect after server restart)\n", many.size());
    else
        std::printf("ClientPVATest: FAIL (%d)\n", failures);
    return failures == 0 ? 0 : 1;
}
