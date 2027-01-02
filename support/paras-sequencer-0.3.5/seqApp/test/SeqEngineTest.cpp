/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file SeqEngineTest.cpp
 * @brief Engine tests: one or more per behaviour rule (docs/DESIGN.md), with a
 *        fake PV back end and a fake clock, so every case is exact and needs no
 *        network.
 */
#include "SeqEngine.h"
#include "SeqLoader.h"

#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

using namespace pseq;

namespace {

/**
 * @brief A minimal test framework: CHECK(cond, "format", ...) counts every
 *        check and prints the failing condition, its line and a message; main()
 *        exits non-zero when any failed.
 *
 * The do { } while(0) lets the macro be used like one statement, also inside an
 * if without braces.
 */
int g_checks = 0, g_failures = 0;
std::string g_test;

#define CHECK(cond, ...)                                                                                            \
    do                                                                                                              \
    {                                                                                                               \
        ++g_checks;                                                                                                 \
        if(!(cond))                                                                                                 \
        {                                                                                                           \
            ++g_failures;                                                                                           \
            std::printf("FAIL [%s] line %d: %s\n", g_test.c_str(), __LINE__, #cond);                                \
            std::printf("     " __VA_ARGS__);                                                                       \
            std::printf("\n");                                                                                      \
        }                                                                                                           \
    } while(0)

/**
 * @brief Time under the test's control: a test sets clock.now forward ("2 s
 *        later") and calls process(), so timer behaviour is checked exactly and
 *        instantly, with no sleeping.
 */
class FakeClock : public IClock
{
public:
    uint64_t now;
    /** @brief A clock at 1 s. */
    FakeClock() : now(1000000) {}
    uint64_t nowUs() { return now; }
    /** @brief Let `ms` milliseconds pass. */
    void advanceMs(uint64_t ms) { now += ms * 1000; }
};

/** @brief One put the fake backend received. */
struct PutRecord
{
    int pv;
    double value;
    std::string text;
    bool wait;
    uint64_t token;
};

/**
 * @brief Stands in for the network: records every put and get the machine
 *        starts (so the test can check them) and keeps the sink, through which
 *        the test plays the server: connections, values, put completions.
 */
class FakeBackend : public IPvBackend
{
public:
    IPvSink* sink;
    std::vector<PutRecord> puts;
    std::vector<std::pair<int, uint64_t> > gets;
    std::vector<unsigned> queues;
    bool refusePuts;
    bool opened;
    bool closed;

    /** @brief A backend that accepts puts, not opened. */
    FakeBackend() : sink(0), refusePuts(false), opened(false), closed(false) {}
    bool open(const Definition& def, unsigned defaultQueue, IPvSink& s, std::string&)
    {
        sink = &s;
        opened = true;
        for(std::size_t i = 0; i < def.pvs.size(); ++i)
            queues.push_back(def.pvs[i].queue ? def.pvs[i].queue : defaultQueue);
        return true;
    }
    bool put(int pv, double value, bool wait, uint64_t token)
    {
        if(refusePuts)
            return false;
        PutRecord r = {pv, value, "", wait, token};
        puts.push_back(r);
        return true;
    }
    bool putString(int pv, const std::string& value, bool wait, uint64_t token)
    {
        if(refusePuts)
            return false;
        PutRecord r = {pv, 0, value, wait, token};
        puts.push_back(r);
        return true;
    }
    bool get(int pv, uint64_t token)
    {
        gets.push_back(std::make_pair(pv, token));
        return true;
    }
    void close() { closed = true; }
};

/** @brief Records everything the machine reports, in order. */
class FakeStatus : public IStatusSink
{
public:
    std::vector<std::string> states;
    std::vector<bool> faults;
    std::vector<std::string> messages;
    std::vector<bool> enables;
    uint64_t transitions;
    int disconnected;
    /** @brief No reports yet. */
    FakeStatus() : transitions(0), disconnected(-1) {}
    void stateChanged(const std::string& name, int, bool fault)
    {
        states.push_back(name);
        faults.push_back(fault);
    }
    void message(const std::string& line) { messages.push_back(line); }
    void counters(uint64_t t, int d)
    {
        transitions = t;
        disconnected = d;
    }
    void enabledChanged(bool on) { enables.push_back(on); }
};

PvData num(double v, int severity = 0)
{
    PvData d;
    d.connected = true;
    d.hasValue = true;
    d.number = v;
    d.severity = severity;
    return d;
}

/* One machine with its fakes. */
/**
 * @brief One machine with its fakes, plus shortcuts: start(json) loads and
 *        starts a definition, connect()/value() deliver PV events, run() lets
 *        the machine process them, completeLastPut() answers the last put.
 */
struct Rig
{
    FakeClock clock;
    FakeBackend backend;
    FakeStatus status;
    std::shared_ptr<Definition> def;
    std::unique_ptr<Machine> m;
    Settings settings;

    bool load(const std::string& json, const std::string& macros = "")
    {
        def.reset(new Definition());
        std::string error;
        if(!loadText(json, "test.json", macros, *def, error, [](const std::string& n) { return FunctionRegistry::exists(n); }))
        {
            std::printf("FAIL [%s] load: %s\n", g_test.c_str(), error.c_str());
            ++g_failures;
            return false;
        }
        return true;
    }
    /**
     * @brief Load `json` and start a machine on the fakes.
     *
     * @return false when it does not load
     */
    bool start(const std::string& json)
    {
        if(!load(json))
            return false;
        m.reset(new Machine(def, backend, clock, &status, settings));
        std::string error;
        if(!m->start(error))
        {
            std::printf("FAIL [%s] start: %s\n", g_test.c_str(), error.c_str());
            ++g_failures;
            return false;
        }
        return true;
    }
    /** @brief The index of PV `name`. */
    int pv(const std::string& name) { return def->pvIndex(name); }
    void connect(const std::string& name, double value, int severity = 0)
    {
        m->pvConnection(pv(name), true);
        m->pvValue(pv(name), num(value, severity));
    }
    void value(const std::string& name, double v, int severity = 0) { m->pvValue(pv(name), num(v, severity)); }
    /** @brief Let the machine handle its queued events. */
    void run() { m->process(); }
    /** @brief The current state's name. */
    std::string state() { return m->stateName(); }
    void completeLastPut(bool ok = true, const std::string& msg = "")
    {
        m->pvPutDone(backend.puts.back().token, ok, msg);
        run();
    }
};

/** @brief The turn-on machine of the design note, with a fault state. */
const char* const kTurnOn = R"JSON({
  "machine": "$(NAME=cav1)-turn-on",
  "start": "idle",
  "pvs": {
    "ready": { "pv": "$(P=LLRF:CAV1:)READY",   "monitor": true },
    "amp":   { "pv": "$(P=LLRF:CAV1:)AMP_AVG", "monitor": true },
    "sp":    { "pv": "$(P=LLRF:CAV1:)AMP_SP" },
    "run":   { "pv": "$(P=LLRF:CAV1:)RUN" },
    "vac":   { "pv": "ca://VAC:CAV1:OK", "monitor": true }
  },
  "states": {
    "idle":  { "when": [ { "guard": "ready && vac", "to": "ramp" } ] },
    "ramp":  { "entry": [ { "put": "run", "value": 1 }, { "put": "sp", "value": 0.2 } ],
               "when": [ { "guard": "!vac", "to": "fault" },
                         { "guard": "amp > 0.9*0.2", "held": "2 s", "to": "on" },
                         { "after": "30 s", "to": "fault" } ] },
    "on":    { "when": [ { "guard": "!vac || !ready", "to": "fault" } ] },
    "fault": { "entry": [ { "put": "run", "value": 0 } ],
               "when": [ { "command": "reset", "to": "idle" } ] }
  },
  "on_disconnect": "fault",
  "on_put_failure": "fault"
})JSON";

/**
 * @brief The complete example: start, turn-on sequence, fault and recovery.
 */
void testTurnOn()
{
    g_test = "turn-on example";
    Rig r;
    if(!r.start(kTurnOn))
        return;
    CHECK(r.state() == "(connecting)", "%s", r.state().c_str());
    CHECK(r.backend.opened, "back end not opened");
    r.connect("ready", 0);
    r.connect("vac", 1);
    r.run();
    CHECK(r.state() == "idle", "after connect: %s", r.state().c_str());
    r.value("ready", 1);
    r.run();
    CHECK(r.state() == "ramp", "%s", r.state().c_str());
    // entry: put run=1 waits, then sp=0.2
    CHECK(r.backend.puts.size() == 1 && r.backend.puts[0].value == 1 && r.backend.puts[0].wait, "first put");
    r.completeLastPut();
    CHECK(r.backend.puts.size() == 2 && r.backend.puts[1].value == 0.2, "second put");
    r.completeLastPut();
    r.connect("amp", 0.19);
    r.run();
    CHECK(r.state() == "ramp", "held not yet: %s", r.state().c_str());
    r.clock.advanceMs(1999);
    r.run();
    CHECK(r.state() == "ramp", "1.999 s: %s", r.state().c_str());
    CHECK(r.m->nextDeadlineUs() > 0, "a held deadline is set");
    r.clock.advanceMs(1);
    r.run();
    CHECK(r.state() == "on", "2 s held: %s", r.state().c_str());
    r.value("vac", 0);
    r.run();
    CHECK(r.state() == "fault" && r.m->fault() == false, "vac lost: %s", r.state().c_str());
    CHECK(r.backend.puts.back().value == 0, "fault puts run=0");
    r.completeLastPut();
    std::string e;
    CHECK(r.m->command("reset", e), "%s", e.c_str());
    r.run();
    CHECK(r.state() == "idle", "reset: %s", r.state().c_str());
    CHECK(r.status.states.size() >= 5, "status saw %d states", (int)r.status.states.size());
    CHECK(r.def->status == "SEQ:cav1-turn-on:", "default status prefix: %s", r.def->status.c_str());
}

/**
 * @brief A guard that is already true when a state is entered fires at once,
 *        without waiting for the next change of its PVs.
 */
void testRule4ImmediateGuard()
{
    g_test = "rule 4: guard already true on entry";
    Rig r;
    if(!r.start(R"({"machine":"m","start":"a","pvs":{"x":{"pv":"X","monitor":true}},"on_disconnect":"a",
        "states":{"a":{"when":[{"guard":"x>5","to":"b"}]},"b":{}}})"))
        return;
    r.connect("x", 10);
    r.run();
    CHECK(r.state() == "b", "%s", r.state().c_str());
}

/**
 * @brief Transitions are checked in file order; when two are true, the first
 *        wins.
 */
void testRule6Order()
{
    g_test = "rule 6: first true transition wins";
    Rig r;
    if(!r.start(R"({"machine":"m","start":"a","pvs":{"x":{"pv":"X","monitor":true}},"on_disconnect":"a",
        "states":{"a":{"when":[{"guard":"x>1","to":"first"},{"guard":"x>0","to":"second"}]},"first":{},"second":{}}})"))
        return;
    r.connect("x", 0);
    r.run();
    r.value("x", 5);
    r.run();
    CHECK(r.state() == "first", "%s", r.state().c_str());
}

/**
 * @brief With a monitor queue, a value that goes 0 -> 1 -> 0 between two checks
 *        is still seen: each update is an event, handled in order.
 */
void testRule7Pulse()
{
    g_test = "rule 7: a pulse between checks is not lost";
    Rig r;
    if(!r.start(R"({"machine":"m","start":"a","pvs":{"x":{"pv":"X","monitor":true,"queue":5}},"on_disconnect":"a",
        "states":{"a":{"when":[{"guard":"x==1","to":"b"}]},"b":{}}})"))
        return;
    r.connect("x", 0);
    r.run();
    r.value("x", 1);
    r.value("x", 0);
    r.run();
    CHECK(r.state() == "b", "%s", r.state().c_str());
    CHECK(r.backend.queues.size() == 1 && r.backend.queues[0] == 5, "queue size passed to the back end");
}

/** @brief Checks: rule 8, a full queue is a fault. */
void testRule8Overflow()
{
    g_test = "rule 8: a full queue is a fault";
    Rig r;
    r.settings.queueCapacity = 16;
    if(!r.start(R"({"machine":"m","start":"a","pvs":{"x":{"pv":"X","monitor":true}},"on_disconnect":"f",
        "states":{"a":{},"f":{}}})"))
        return;
    r.connect("x", 0);
    r.run();
    for(int i = 0; i < 40; ++i)
        r.value("x", i);
    r.run();
    CHECK(r.state() == "f" && r.m->fault(), "%s", r.state().c_str());
    bool said = false;
    for(std::size_t i = 0; i < r.status.messages.size(); ++i)
        said = said || r.status.messages[i].find("event queue full") != std::string::npos;
    CHECK(said, "message about the full queue");
}

/**
 * @brief A disconnected, never-received or INVALID input makes the guard false,
 *        whatever the expression says.
 */
void testRule9BadData()
{
    g_test = "rule 9: bad data never satisfies a guard";
    const char* def = R"({"machine":"m","start":"a","pvs":{"x":{"pv":"X","monitor":true},"y":{"pv":"Y","monitor":true}},
        "on_disconnect":"a","states":{"a":{"when":[{"guard":"x>0 || y>0","to":"b"}]},"b":{}}})";
    {
        Rig r;
        if(!r.start(def))
            return;
        r.connect("x", 0);
        r.m->pvConnection(r.pv("y"), true);   // connected, no value yet
        r.run();
        CHECK(r.state() == "a", "no value: %s", r.state().c_str());
        r.value("x", 1, 3);   // INVALID
        r.run();
        CHECK(r.state() == "a", "INVALID: %s", r.state().c_str());
        r.value("y", 1, 2);   // MAJOR: still valid, but x is INVALID so the guard is false
        r.run();
        CHECK(r.state() == "a", "one input INVALID: %s", r.state().c_str());
        r.value("x", 0, 1);   // MINOR is valid
        r.run();
        CHECK(r.state() == "b", "MINOR and MAJOR do not block: %s", r.state().c_str());
    }
}

/**
 * @brief Losing a PV the current state uses sends the machine to on_disconnect;
 *        losing a PV only other states use does not.
 */
void testRule10Disconnect()
{
    g_test = "rule 10: disconnect of a used PV";
    Rig r;
    if(!r.start(R"({"machine":"m","start":"a","pvs":{"x":{"pv":"X","monitor":true},"z":{"pv":"Z","monitor":true}},
        "on_disconnect":"lost","states":{"a":{"when":[{"guard":"x>0","to":"b"}]},"b":{},
        "lost":{"when":[{"command":"reset","to":"a"}]}}})"))
        return;
    r.connect("x", 0);
    r.connect("z", 0);
    r.run();
    r.m->pvConnection(r.pv("z"), false);   // not used by state a
    r.run();
    CHECK(r.state() == "a", "unused PV: %s", r.state().c_str());
    CHECK(r.status.disconnected == 1, "disconnected count %d", r.status.disconnected);
    r.m->pvConnection(r.pv("x"), false);
    r.run();
    CHECK(r.state() == "lost" && r.m->fault(), "used PV: %s", r.state().c_str());
}

/**
 * @brief "after" fires when the time in the state is up; "held" needs the guard
 *        true for the whole time; both are cancelled when the state is left.
 */
void testTimers()
{
    g_test = "rules 11-13: after, held, timers cancelled";
    Rig r;
    if(!r.start(R"({"machine":"m","start":"a","pvs":{"x":{"pv":"X","monitor":true}},"on_disconnect":"a",
        "states":{"a":{"when":[{"guard":"x>0","held":"500 ms","to":"b"},{"after":"10 s","to":"late"}]},
                  "b":{"when":[{"after":0.2,"to":"c"}]},"c":{},"late":{}}})"))
        return;
    r.connect("x", 1);
    r.run();
    r.clock.advanceMs(300);
    r.value("x", 0);   // drops: held restarts
    r.run();
    r.value("x", 1);
    r.run();
    r.clock.advanceMs(300);
    r.run();
    CHECK(r.state() == "a", "held restarted after the drop: %s", r.state().c_str());
    r.clock.advanceMs(200);
    r.run();
    CHECK(r.state() == "b", "held 500 ms: %s", r.state().c_str());
    r.clock.advanceMs(10000);   // a's "after 10 s" must not fire any more
    r.run();
    CHECK(r.state() == "c", "b's after 0.2 s, not a's 10 s: %s", r.state().c_str());
}

/** @brief Checks: rule 3, a put that fails, times out or cannot be sent. */
void testPutFailure()
{
    g_test = "rule 3: put fails, times out, or cannot be sent";
    const char* def = R"({"machine":"m","start":"a","on_put_failure":"bad","on_disconnect":"bad",
        "pvs":{"y":{"pv":"Y"}},"states":{"a":{"entry":[{"put":"y","value":3,"timeout":"2 s"},{"log":"after put"}]},"bad":{}}})";
    {
        Rig r;
        if(!r.start(def))
            return;
        r.connect("y", 0);
        r.run();
        r.completeLastPut(false, "out of limits");
        CHECK(r.state() == "bad" && r.m->fault(), "failed put: %s", r.state().c_str());
    }
    {
        Rig r;
        if(!r.start(def))
            return;
        r.connect("y", 0);
        r.run();
        r.clock.advanceMs(1999);
        r.run();
        CHECK(r.state() == "a", "before the timeout: %s", r.state().c_str());
        r.clock.advanceMs(1);
        r.run();
        CHECK(r.state() == "bad", "timeout: %s", r.state().c_str());
        // the late completion is ignored
        r.m->pvPutDone(r.backend.puts[0].token, true, "");
        r.run();
        CHECK(r.state() == "bad", "late completion ignored: %s", r.state().c_str());
    }
    {
        Rig r;
        r.backend.refusePuts = true;
        if(!r.start(def))
            return;
        r.connect("y", 0);
        r.run();
        CHECK(r.state() == "bad", "not sent: %s", r.state().c_str());
    }
}

/**
 * @brief While entry actions run, value changes are queued; the transitions are
 *        checked once the entry actions are done, with all values applied.
 */
void testRule2Deferred()
{
    g_test = "rule 2: events during entry are queued, then checked";
    Rig r;
    if(!r.start(R"({"machine":"m","start":"a","on_put_failure":"a","on_disconnect":"a",
        "pvs":{"x":{"pv":"X","monitor":true},"y":{"pv":"Y"}},
        "states":{"a":{"entry":[{"put":"y","value":1}],"when":[{"guard":"x==7","to":"b"}]},"b":{}}})"))
        return;
    r.connect("x", 0);
    r.connect("y", 0);
    r.run();
    r.value("x", 7);   // arrives while the put waits
    r.value("x", 0);
    r.run();
    CHECK(r.state() == "a", "still entering: %s", r.state().c_str());
    r.completeLastPut();
    CHECK(r.state() == "b", "the queued 7 was checked after entry: %s", r.state().c_str());
}

/** @brief Checks: put without wait, get, and a computed put. */
void testNoWaitAndGetAndCalc()
{
    g_test = "put without wait, get, computed put";
    Rig r;
    if(!r.start(R"({"machine":"m","start":"a","on_put_failure":"bad","on_disconnect":"bad",
        "pvs":{"x":{"pv":"X","monitor":true},"g":{"pv":"G"},"y":{"pv":"Y"},"s":{"pv":"S"}},
        "states":{"a":{"entry":[{"put":"y","value":5,"wait":false},{"get":"g"},{"put":"y","calc":"g*2+x"},
                                {"put":"s","value":"hello"}],
                       "when":[{"after":"1 s","to":"done"}]},"done":{},"bad":{}}})"))
        return;
    r.connect("x", 1);
    r.m->pvConnection(r.pv("g"), true);
    r.m->pvConnection(r.pv("y"), true);
    r.run();
    CHECK(r.state() == "(connecting)", "waits for s: %s", r.state().c_str());
    r.m->pvConnection(r.pv("s"), true);
    r.run();
    CHECK(r.backend.puts.size() == 1 && !r.backend.puts[0].wait, "no-wait put sent");
    CHECK(r.backend.gets.size() == 1, "get sent after the no-wait put");
    if(r.backend.gets.empty())
        return;
    r.m->pvGetDone(r.backend.gets[0].second, true, num(10), "");
    r.run();
    CHECK(r.backend.puts.size() == 2 && r.backend.puts[1].value == 21, "calc put g*2+x = %g",
          r.backend.puts.size() > 1 ? r.backend.puts[1].value : -1);
    r.completeLastPut();
    CHECK(r.backend.puts.size() == 3 && r.backend.puts[2].text == "hello", "string put");
    r.completeLastPut();
    r.clock.advanceMs(1000);
    r.run();
    CHECK(r.state() == "done", "%s", r.state().c_str());
}

/** @brief Checks: a computed put with an invalid input fails. */
void testCalcInvalid()
{
    g_test = "computed put with invalid input fails";
    Rig r;
    if(!r.start(R"({"machine":"m","start":"a","on_put_failure":"bad","on_disconnect":"bad",
        "pvs":{"x":{"pv":"X","monitor":true},"y":{"pv":"Y"}},
        "states":{"a":{"entry":[{"put":"y","calc":"x+1"}]},"bad":{}}})"))
        return;
    r.connect("x", 1, 3);   // INVALID
    r.m->pvConnection(r.pv("y"), true);
    r.run();
    CHECK(r.state() == "bad", "%s", r.state().c_str());
}

int g_calls = 0;

/** @brief Checks: rule 23, BSP calls. */
void testBspCalls()
{
    g_test = "rule 23: BSP calls";
    static FakeClock* clockForSlow = 0;
    FunctionRegistry::add("good", [](const std::vector<double>& a) {
        ++g_calls;
        return a.size() == 2 && a[0] == 200 ? 0 : 9;
    });
    FunctionRegistry::add("broken", [](const std::vector<double>&) { return 5; });
    FunctionRegistry::add("slow", [](const std::vector<double>&) {
        clockForSlow->now += 2500;   // 2.5 ms
        return 0;
    });
    const char* fmt = R"({"machine":"m","start":"a","on_put_failure":"bad",
        "states":{"a":{"entry":[{"call":"%s","args":[200,1]}],"when":[{"after":0,"to":"ok"}]},"ok":{},"bad":{}}})";
    char buf[512];
    {
        Rig r;
        std::snprintf(buf, sizeof buf, fmt, "good");
        if(!r.start(buf))
            return;
        r.run();
        CHECK(g_calls == 1 && r.state() == "ok", "%s", r.state().c_str());
    }
    {
        Rig r;
        std::snprintf(buf, sizeof buf, fmt, "broken");
        if(!r.start(buf))
            return;
        r.run();
        CHECK(r.state() == "bad", "non-zero return: %s", r.state().c_str());
    }
    {
        Rig r;
        clockForSlow = &r.clock;
        std::snprintf(buf, sizeof buf, fmt, "slow");
        if(!r.start(buf))
            return;
        r.run();
        CHECK(r.state() == "bad", "over budget: %s", r.state().c_str());
        bool said = false;
        for(std::size_t i = 0; i < r.status.messages.size(); ++i)
            said = said || r.status.messages[i].find("over its budget") != std::string::npos;
        CHECK(said, "overrun logged with its length");
    }
    {
        Rig r;
        r.settings.callBudgetUs = 5000;
        clockForSlow = &r.clock;
        std::snprintf(buf, sizeof buf, fmt, "slow");
        if(!r.start(buf))
            return;
        r.run();
        CHECK(r.state() == "ok", "within a larger budget: %s", r.state().c_str());
    }
}

/** @brief Checks: rules 14 to 16, disable, commands and override. */
void testOperatorControl()
{
    g_test = "rules 14-16: disable, commands, override";
    Rig r;
    if(!r.start(R"({"machine":"m","start":"a","pvs":{"x":{"pv":"X","monitor":true}},"on_disconnect":"a",
        "states":{"a":{"when":[{"guard":"x>0","to":"b"},{"command":"go","to":"c"}]},"b":{},"c":{}}})"))
        return;
    r.connect("x", 0);
    r.run();
    r.m->setEnabled(false);
    r.run();
    CHECK(!r.m->enabled() && !r.status.enables.empty() && !r.status.enables.back(), "disabled");
    r.value("x", 1);
    r.run();
    CHECK(r.state() == "a", "disabled: no transition: %s", r.state().c_str());
    r.m->setEnabled(true);
    r.run();
    CHECK(r.state() == "b", "enable checks at once: %s", r.state().c_str());
    std::string e;
    CHECK(!r.m->command("nope", e) && !e.empty(), "unknown command refused");
    CHECK(!r.m->overrideState("nowhere", "test", e), "unknown state refused");
    CHECK(r.m->overrideState("a", "operator1", e), "%s", e.c_str());
    r.run();
    CHECK(r.state() == "b", "override to a, then x>0 still true fires again: %s", r.state().c_str());
    bool logged = false;
    std::vector<std::string> tail = r.m->logTail(50);
    for(std::size_t i = 0; i < tail.size(); ++i)
        logged = logged || tail[i].find("override by operator1") != std::string::npos;
    CHECK(logged, "override logged with who");
    r.value("x", 0);
    r.run();
    CHECK(r.m->overrideState("a", "", e), "%s", e.c_str());
    r.run();
    CHECK(r.state() == "a", "%s", r.state().c_str());
    CHECK(r.m->command("go", e), "go: %s", e.c_str());
    r.run();
    CHECK(r.state() == "c", "command: %s", r.state().c_str());
}

/** @brief Checks: the commands allowed in each state, and refusals. */
void testAllowedCommands()
{
    g_test = "commands allowed per state, refusals (design doc R3)";
    Rig r;
    if(!r.start(R"({"machine":"cav","start":"OFF","pvs":{"trip":{"pv":"T","monitor":true}},"on_disconnect":"FAULT",
        "states":{"OFF":{"when":[{"command":"RfOn","to":"SEL"}]},
                  "SEL":{"when":[{"guard":"trip","to":"FAULT"},{"command":"Lock","to":"LOCKED"},{"command":"RfOff","to":"OFF"},
                                 {"command":"Lock","to":"OFF","doc":"never: the first Lock wins"}]},
                  "LOCKED":{"when":[{"command":"Unlock","to":"SEL"},{"command":"RfOff","to":"OFF"}]},
                  "FAULT":{"when":[{"command":"Reset","to":"OFF"}]}}})"))
        return;
    CHECK(r.m->allowedCommands().empty(), "none while connecting");
    r.connect("trip", 0);
    r.run();
    CHECK(r.m->allowedCommands() == std::vector<std::string>({"RfOn"}), "OFF: RfOn");
    std::string e;
    CHECK(!r.m->command("Lock", e) && e == "Lock not allowed in OFF", "Lock in OFF refused: %s", e.c_str());
    CHECK(!r.status.messages.empty() && r.status.messages.back() == "Lock not allowed in OFF",
          "refusal reaches the status message");
    CHECK(r.state() == "OFF", "refusal changes nothing");
    e.clear();
    CHECK(r.m->command("RfOn", e), "%s", e.c_str());
    r.run();
    CHECK(r.state() == "SEL" && r.m->allowedCommands() == std::vector<std::string>({"Lock", "RfOff"}),
          "SEL: Lock, RfOff (once each, in order)");
    r.m->setEnabled(false);
    r.run();
    CHECK(r.m->allowedCommands().empty(), "none while disabled");
    CHECK(!r.m->command("Lock", e) && e == "Lock not allowed: cav is disabled", "disabled: %s", e.c_str());
    r.m->setEnabled(true);
    r.run();
    e.clear();
    r.value("trip", 1);          // the trip is queued, not yet processed:
    CHECK(r.m->command("Lock", e), "Lock accepted in SEL: %s", e.c_str());
    r.run();
    CHECK(r.state() == "FAULT", "event order: trip first, then Lock no longer applies: %s", r.state().c_str());
    bool logged = false;
    std::vector<std::string> tail = r.m->logTail(10);
    for(std::size_t i = 0; i < tail.size(); ++i)
        logged = logged || tail[i].find("command Lock ignored in state FAULT") != std::string::npos;
    CHECK(logged, "an accepted command that no longer applies is logged");
    CHECK(r.m->allowedCommands() == std::vector<std::string>({"Reset"}), "FAULT: Reset");
}

/**
 * @brief Checks: a failure in the fault state's own entry stays there (no
 *        loop).
 */
void testFaultStateEntryFails()
{
    g_test = "a failure in the fault state's own entry stays there (no loop)";
    Rig r;
    if(!r.start(R"({"machine":"m","start":"ok","pvs":{"x":{"pv":"X","monitor":true},"run":{"pv":"RUN"},
        "y":{"pv":"Y","monitor":true}},
        "on_disconnect":"fault","on_put_failure":"fault",
        "states":{"ok":{"when":[{"guard":"x>0","to":"fault"},{"guard":"y>0","to":"fault"}]},
                  "fault":{"entry":[{"put":"run","value":0},{"log":"after the put"}],
                           "when":[{"command":"reset","to":"ok"}]}}})"))
        return;
    r.connect("x", 0);
    r.connect("y", 0);
    r.m->pvConnection(r.pv("run"), true);
    r.run();
    CHECK(r.state() == "ok", "%s", r.state().c_str());
    const uint64_t before = r.m->transitions();
    r.backend.refusePuts = true;              // the board is gone
    r.m->pvConnection(r.pv("x"), false);      // used by ok: on_disconnect
    r.run();
    CHECK(r.state() == "fault", "disconnect -> fault: %s", r.state().c_str());
    CHECK(r.m->transitions() == before + 1, "one transition, no loop: %llu",
          static_cast<unsigned long long>(r.m->transitions() - before));
    CHECK(r.m->enabled(), "no loop detected (still enabled)");
    bool stayed = false, skipped = true;
    std::vector<std::string> tail = r.m->logTail(10);
    for(std::size_t i = 0; i < tail.size(); ++i)
    {
        stayed = stayed || tail[i].find("already in fault, its remaining entry actions skipped") != std::string::npos;
        skipped = skipped && tail[i].find("after the put") == std::string::npos;
    }
    CHECK(stayed, "logged: stays in fault");
    CHECK(skipped, "the rest of fault's entry is skipped");
    r.m->pvConnection(r.pv("y"), false);      // a further disconnect while in fault
    r.run();
    CHECK(r.m->transitions() == before + 1 && r.state() == "fault", "a further failure in fault: stays");
    r.backend.refusePuts = false;
    r.connect("x", 0);
    r.connect("y", 0);
    std::string e;
    CHECK(r.m->command("reset", e), "%s", e.c_str());
    r.run();
    CHECK(r.state() == "ok" && !r.m->fault(), "reset once the board is back: %s", r.state().c_str());
}

/** @brief Checks: rule 19, a loop between states. */
void testRule19Loop()
{
    g_test = "rule 19: a loop between states";
    Rig r;
    r.settings.maxTransitionsPerSecond = 10;
    if(!r.start(R"({"machine":"m","start":"a","on_fault":"stuck","pvs":{"x":{"pv":"X","monitor":true}},"on_disconnect":"a",
        "states":{"a":{"when":[{"guard":"x>0","to":"b"}]},"b":{"when":[{"guard":"x>0","to":"a"}]},"stuck":{}}})"))
        return;
    r.connect("x", 1);
    r.run();
    CHECK(r.state() == "stuck" && r.m->fault() && !r.m->enabled(), "%s", r.state().c_str());
}

/** @brief Checks: rule 17, start waits for the PVs, then times out. */
void testRule17Start()
{
    g_test = "rule 17: start waits for the PVs, then times out";
    Rig r;
    r.settings.connectTimeoutMs = 3000;
    if(!r.start(R"({"machine":"m","start":"a","on_disconnect":"nolink",
        "pvs":{"x":{"pv":"X","monitor":true},"y":{"pv":"Y","monitor":true}},
        "states":{"a":{"when":[{"guard":"x>0 && y>0","to":"b"}]},"b":{},"nolink":{}}})"))
        return;
    r.connect("x", 1);
    r.run();
    CHECK(r.state() == "(connecting)", "%s", r.state().c_str());
    r.clock.advanceMs(3000);
    r.run();
    CHECK(r.state() == "nolink" && r.m->fault(), "%s", r.state().c_str());
}

/** @brief Checks: the pseqShow output. */
void testShow()
{
    g_test = "pseqShow output";
    Rig r;
    if(!r.start(kTurnOn))
        return;
    r.connect("ready", 0);
    r.connect("vac", 1);
    r.run();
    const std::string s = r.m->show();
    CHECK(s.find("state idle") != std::string::npos, "%s", s.c_str());
    CHECK(s.find("now false") != std::string::npos, "guard result shown");
    CHECK(s.find("DISCONNECTED") != std::string::npos, "amp not connected shown");
}

/** @brief Checks: a failure with nowhere to go. */
void testNoTargetStays()
{
    g_test = "failure with nowhere to go";
    Rig r;
    // on_put_failure points to the same state: the machine re-enters and tries again
    if(!r.start(R"({"machine":"m","start":"a","pvs":{"x":{"pv":"X","monitor":true}},"on_disconnect":"a",
        "states":{"a":{}}})"))
        return;
    r.connect("x", 1);
    r.run();
    r.m->pvConnection(r.pv("x"), false);
    r.run();
    CHECK(r.state() == "a", "%s", r.state().c_str());
}


/**
 * @brief A back end whose open() fails, as with no network: start() must report
 *        it.
 */
class RefusingBackend : public FakeBackend
{
public:
    bool open(const Definition&, unsigned, IPvSink&, std::string& error)
    {
        error = "no network";
        return false;
    }
};

/**
 * @brief Checks: rule 10 during entry, and operator inputs during start and
 *        entry.
 */
void testDuringEntryAndStart()
{
    g_test = "rule 10 during entry; operator inputs during start and entry";
    const char* def = R"({"machine":"m","start":"a","on_disconnect":"lost","on_put_failure":"bad",
        "pvs":{"x":{"pv":"X","monitor":true},"y":{"pv":"Y"},"w":{"pv":"W","monitor":true}},
        "states":{"a":{"entry":[{"put":"y","value":1}],"when":[{"guard":"x>0","to":"b"},{"command":"go","to":"b"}],
                       "on_disconnect":"alost","on_put_failure":"abad"},
                  "b":{"when":[{"guard":"w>0","to":"a"}]},"lost":{},"bad":{},"alost":{},"abad":{}}})";
    {
        Rig r;
        if(!r.start(def))
            return;
        r.connect("x", 0);
        r.connect("y", 0);
        r.run();
        CHECK(r.backend.puts.size() == 1, "entry put waiting");
        r.m->pvConnection(r.pv("y"), false);   // used by state a, while its put waits
        r.run();
        CHECK(r.state() == "alost" && r.m->fault(), "state-level on_disconnect during entry: %s", r.state().c_str());
        r.m->pvPutDone(r.backend.puts[0].token, true, "");   // late
        r.run();
        CHECK(r.state() == "alost", "late completion ignored: %s", r.state().c_str());
    }
    {
        Rig r;
        if(!r.start(def))
            return;
        r.connect("x", 0);
        r.connect("y", 0);
        r.run();
        r.completeLastPut(false, "limits");
        CHECK(r.state() == "abad", "state-level on_put_failure: %s", r.state().c_str());
    }
    {
        Rig r;
        if(!r.start(def))
            return;
        std::string e;
        CHECK(!r.m->command("go", e) && e == "go not allowed: m is still connecting",
              "command refused while connecting: %s", e.c_str());
        e.clear();
        r.m->setEnabled(false);
        CHECK(r.m->overrideState("b", "op", e), "%s", e.c_str());
        r.run();
        CHECK(r.state() == "b" && !r.m->enabled(), "override and disable while connecting: %s", r.state().c_str());
        r.m->setEnabled(true);
        r.run();
        CHECK(r.m->enabled(), "enabled again");
        CHECK(r.m->overrideState("a", "op", e), "%s", e.c_str());
        r.connect("x", 0);
        r.connect("y", 0);
        r.run();
        CHECK(r.state() == "a" && r.backend.puts.size() == 1, "in a, put waiting: %s", r.state().c_str());
        CHECK(r.m->command("go", e), "%s", e.c_str());   // accepted in a, deferred during entry
        r.m->setEnabled(false);   // urgent during entry: the deferred command then finds it disabled
        r.completeLastPut();
        CHECK(r.state() == "a" && !r.m->enabled(), "disabled during entry: %s", r.state().c_str());
        bool ignored = false;
        std::vector<std::string> tail = r.m->logTail(30);
        for(std::size_t i = 0; i < tail.size(); ++i)
            ignored = ignored || tail[i].find("ignored: disabled") != std::string::npos;
        CHECK(ignored, "command ignored while disabled");
        r.m->setEnabled(true);
        r.run();
        CHECK(r.m->overrideState("b", "op", e), "%s", e.c_str());   // override during nothing pending
        r.run();
        CHECK(!r.m->command("go", e) && e == "go not allowed in b", "b has no go: refused at once: %s", e.c_str());
        tail = r.m->logTail(10);
        ignored = false;
        for(std::size_t i = 0; i < tail.size(); ++i)
            ignored = ignored || tail[i].find("command refused: go not allowed in b") != std::string::npos;
        CHECK(ignored, "refusal logged");
    }
    {
        Rig r;
        if(!r.start(def))
            return;
        r.connect("x", 0);
        r.connect("y", 0);
        r.run();
        std::string e;
        r.m->overrideState("lost", "op", e);   // urgent during entry
        r.run();
        CHECK(r.state() == "lost", "override during entry: %s", r.state().c_str());
    }
}

/**
 * @brief Checks: settings, wake-up, get failure, no-wait failure and a backend
 *        refusal.
 */
void testMisc()
{
    g_test = "settings, wake-up, get failure, no-wait failure, back end refusal";
    setenv("PSEQ_PUT_TIMEOUT_MS", "2500", 1);
    setenv("PSEQ_QUEUE", "5", 1);   // below its minimum: ignored
    setenv("PSEQ_MONITOR_QUEUE", "abc", 1);
    Settings s = Settings::fromEnvironment();
    CHECK(s.putTimeoutMs == 2500 && s.queueCapacity == 1000 && s.defaultMonitorQueue == 10, "environment settings");
    unsetenv("PSEQ_PUT_TIMEOUT_MS");
    unsetenv("PSEQ_QUEUE");
    unsetenv("PSEQ_MONITOR_QUEUE");
    FunctionRegistry::add("named", [](const std::vector<double>&) { return 0; });
    const std::vector<std::string> names = FunctionRegistry::names();
    bool found = false;
    for(std::size_t i = 0; i < names.size(); ++i)
        found = found || names[i] == "named";
    CHECK(found, "registry lists its functions");
    OsalClock real;
    const uint64_t t0 = real.nowUs();
    CHECK(real.nowUs() >= t0, "OSAL clock is monotonic");
    {
        Rig r;
        if(!r.start(R"({"machine":"m","start":"a","on_put_failure":"bad","on_disconnect":"bad",
            "pvs":{"g":{"pv":"G"},"y":{"pv":"Y"}},
            "states":{"a":{"entry":[{"put":"y","value":1,"wait":false},{"get":"g"}]},"bad":{}}})"))
            return;
        int wakes = 0;
        r.m->setWakeup([&wakes]() { ++wakes; });
        r.m->pvConnection(r.pv("g"), true);
        r.m->pvConnection(r.pv("y"), true);
        CHECK(wakes == 2, "each post wakes the machine (%d)", wakes);
        r.run();
        r.m->pvPutDone(r.backend.puts[0].token, false, "no-wait put refused");   // logged only
        r.m->pvGetDone(r.backend.gets[0].second, false, PvData(), "timeout on the server");
        r.run();
        CHECK(r.state() == "bad", "get failure: %s", r.state().c_str());
        r.m->setWakeup(std::function<void()>());
    }
    {
        Rig r;
        RefusingBackend refusing;
        if(!r.load(R"({"machine":"m","start":"a","states":{"a":{}}})"))
            return;
        Machine m(r.def, refusing, r.clock, 0, r.settings);
        std::string e;
        CHECK(!m.start(e) && e == "no network", "back end refusal reported: %s", e.c_str());
        CHECK(!m.process(), "an idle machine does nothing");
    }
    {
        // no on_disconnect target reachable: the start times out and starts anyway
        Rig r;
        r.settings.connectTimeoutMs = 100;
        if(!r.start(R"({"machine":"m","start":"a","states":{"a":{}}})"))
            return;
        r.clock.advanceMs(100);
        r.run();
        CHECK(r.state() == "a", "a machine with no PVs starts at once: %s", r.state().c_str());
    }
}

} // namespace

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    testTurnOn();
    testRule4ImmediateGuard();
    testRule6Order();
    testRule7Pulse();
    testRule8Overflow();
    testRule9BadData();
    testRule10Disconnect();
    testTimers();
    testPutFailure();
    testRule2Deferred();
    testNoWaitAndGetAndCalc();
    testCalcInvalid();
    testBspCalls();
    testOperatorControl();
    testAllowedCommands();
    testFaultStateEntryFails();
    testRule19Loop();
    testRule17Start();
    testShow();
    testNoTargetStays();
    testDuringEntryAndStart();
    testMisc();
    std::printf("SeqEngineTest: %s (%d checks)\n", g_failures ? "FAIL" : "PASS", g_checks);
    return g_failures ? 1 : 0;
}
