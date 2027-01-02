/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file SeqLoaderTest.cpp
 * @brief Loader tests: every kind of bad definition is refused with a message
 *        that names the file, the state and the part; good ones load as
 *        written.
 */
#include "SeqLoader.h"

#include <cstdio>
#include <cstdlib>
#include <string>

using namespace pseq;

namespace {

int g_checks = 0, g_failures = 0;

/**
 * @brief check(): count a check, print it when it fails. main() exits non-zero
 *        if any failed, which is how make test knows.
 */
void check(bool ok, const std::string& what, const std::string& detail = std::string())
{
    ++g_checks;
    if(!ok)
    {
        ++g_failures;
        std::printf("FAIL %s\n     %s\n", what.c_str(), detail.c_str());
    }
}

/**
 * @brief The FunctionCheck the loader gets: pretends only these BSP functions
 *        are registered, so "call" actions can be tested without an IOC.
 */
bool registered(const std::string& name)
{
    return name == "tunerStep";
}

/** @brief The definition must be refused with an error containing `expect`. */
void refused(const std::string& what, const std::string& json, const std::string& expect,
             const std::string& macros = "")
{
    Definition d;
    std::string e;
    const bool ok = loadText(json, "bad.json", macros, d, e, registered);
    check(!ok && e.find(expect) != std::string::npos && e.compare(0, 9, "bad.json:") == 0, what,
          ok ? std::string("loaded") : e);
}

const std::string kBase = R"({"machine":"m","start":"a","on_disconnect":"a","on_put_failure":"a",
  "pvs":{"x":{"pv":"$(P=)X","monitor":true},"y":"$(P=)Y"},
  "states":{"a":{"when":[{"guard":"x>1","to":"b"}]},"b":{}}})";

/**
 * @brief The base definition with `from` replaced by `to` (a variant to load).
 */
std::string with(const std::string& from, const std::string& to)
{
    std::string s = kBase;
    const std::size_t p = s.find(from);
    if(p == std::string::npos)
    {
        std::printf("test bug: '%s' not in the base definition\n", from.c_str());
        std::exit(2);
    }
    return s.replace(p, from.size(), to);
}

} // namespace

/**
 * @brief Runs the loader tests and prints the result; a failed check makes the
 *        program fail.
 */
int main(int argc, char** argv)
{
    // ---- durations ----
    int64_t ms = -1;
    check(parseDuration("2 s", ms) && ms == 2000, "2 s");
    check(parseDuration("500 ms", ms) && ms == 500, "500 ms");
    check(parseDuration("1.5s", ms) && ms == 1500, "1.5s");
    check(parseDuration("2 min", ms) && ms == 120000, "2 min");
    check(parseDuration("1 h", ms) && ms == 3600000, "1 h");
    check(parseDuration("3", ms) && ms == 3000, "bare number is seconds");
    check(!parseDuration("fast", ms), "words refused");
    check(!parseDuration("-1 s", ms), "negative refused");
    check(!parseDuration("2 weeks", ms), "unknown unit refused");

    // ---- a good definition ----
    {
        Definition d;
        std::string e;
        check(loadText(kBase, "good.json", "P=LLRF:", d, e, registered), "base loads", e);
        check(d.pvs.size() == 2 && d.pvs[0].pv == "LLRF:X" && d.pvs[1].pv == "LLRF:Y", "macros expanded");
        check(d.states.size() == 2 && d.start == 0, "states in file order");
        check(d.states[0].transitions[0].guard.calcText == "A>1", "guard mapped to A..L",
              d.states[0].transitions[0].guard.calcText);
        check(d.states[0].pvsUsed.size() == 1 && d.states[0].pvsUsed[0] == 0, "PVs used by the state");
        check(d.status == "SEQ:m:", "default status prefix", d.status);
        check(d.onFault == 0, "on_fault defaults to on_put_failure");
    }
    {
        Definition d;
        std::string e;
        check(loadText(kBase, "good.json", "SEQ=SEQ:RF:", d, e, registered) && d.status == "SEQ:RF:m:",
              "SEQ from the macros", d.status + e);
        setenv("SEQ", "SEQ:VAC:", 1);
        check(loadText(kBase, "good.json", "", d, e, registered) && d.status == "SEQ:VAC:m:", "SEQ from the environment",
              d.status + e);
        check(loadText(with("\"start\"", "\"status\":\"$(SEQ)$(NAME=x):\",\"start\""), "good.json", "NAME=cav1", d, e,
                       registered) &&
                  d.status == "SEQ:VAC:cav1:",
              "status from macros", d.status + e);
        unsetenv("SEQ");
    }
    {
        Definition d;
        std::string e;
        const std::string full = R"({"machine":"full","start":"a","on_disconnect":"f","on_put_failure":"f","on_fault":"f",
          "doc":"every kind of part",
          "pvs":{"amp":{"pv":"pva://AMP","field":"alarm.severity","monitor":true,"queue":20,"doc":"severity"},
                 "sp":"ca://SP","h":{"pv":"H","monitor":true}},
          "states":{
            "a":{"doc":"start","entry":[{"put":"sp","value":1.5,"timeout":"3 s","doc":"x"},{"put":"sp","calc":"amp+1","wait":false},
                     {"get":"sp","timeout":0.5},{"call":"tunerStep","args":[200,-1],"timeout":"5 ms"},{"log":"in a"},
                     {"put":"sp","value":"text"},{"put":"sp","value":true}],
                 "when":[{"guard":"MAX(amp,h)>=2 AND h # 0","held":"1.5 s","to":"b","doc":"both"},{"after":"1 min","to":"f"},
                         {"command":"stop","to":"f"},{"command":"stop","to":"b"}],
                 "on_disconnect":"b","on_put_failure":"b"},
            "b":{"when":[{"guard":"h>1e3 || h<0x10","to":"a"}]},"f":{}}})";
        check(loadText(full, "full.json", "", d, e, registered), "every part loads", e);
        if(d.states.size() == 3)
        {
            const State& a = d.states[0];
            check(a.entry.size() == 7, "seven actions");
            check(a.entry[0].timeoutMs == 3000 && a.entry[2].timeoutMs == 500 && a.entry[3].timeoutMs == 5, "timeouts");
            check(a.entry[1].hasCalc && !a.entry[1].wait, "calc, no wait");
            check(a.entry[3].kind == Action::CALL && a.entry[3].args.size() == 2, "call args");
            check(a.entry[5].isString && a.entry[5].text == "text" && a.entry[6].number == 1, "string and bool values");
            check(a.transitions[0].heldMs == 1500 && a.transitions[0].guard.inputs.size() == 2, "held guard, two inputs");
            check(a.transitions[0].guard.calcText == "MAX(A,B)>=2 AND B # 0", "calc words kept",
                  a.transitions[0].guard.calcText);
            check(d.states[1].transitions[0].guard.calcText == "A>1e3 || A<0x10", "numbers kept",
                  d.states[1].transitions[0].guard.calcText);
            check(a.transitions[1].afterMs == 60000, "after 1 min");
            check(d.commands.size() == 1 && d.commands[0] == "stop", "commands listed once");
            check(a.onDisconnect == 1 && a.onPutFailure == 1 && d.onFault == 2, "fault targets");
            check(d.pvs[0].queue == 20 && d.pvs[0].field == "alarm.severity", "queue and field");
            check(a.transitions[0].describe() == "MAX(amp,h)>=2 AND h # 0 held 1500 ms", "describe",
                  a.transitions[0].describe());
            check(d.states[1].transitions[0].describe() == "h>1e3 || h<0x10", "describe a plain guard");
            check(a.transitions[1].describe() == "after 60 s" && a.transitions[2].describe() == "command stop",
                  "describe after and command");
        }
    }

    // ---- refused ----
    refused("not JSON", "{\"machine\": ", "not valid JSON");
    refused("not an object", "[1,2]", "one JSON object");
    refused("unknown key", with("\"start\"", "\"strat\":1,\"start\""), "unknown key \"strat\"");
    refused("machine missing", with("\"machine\":\"m\",", ""), "\"machine\" is missing");
    refused("machine empty", with("\"machine\":\"m\"", "\"machine\":\"\""), "\"machine\" is empty");
    refused("start missing", with("\"start\":\"a\",", ""), "\"start\" is missing");
    refused("start unknown", with("\"start\":\"a\"", "\"start\":\"z\""), "state 'z', which does not exist");
    refused("no states", with("\"states\":{\"a\":{\"when\":[{\"guard\":\"x>1\",\"to\":\"b\"}]},\"b\":{}}", "\"states\":{}"),
            "at least one state");
    refused("macro missing", with("$(P=)X", "$(Q)X"), "macro $(Q) is not defined");
    refused("macro unterminated", "{\"machine\": \"$(P\n\"}", "unterminated macro");
    refused("bad macro list", kBase, "is not NAME=value", "P");
    refused("unknown target", with("\"to\":\"b\"", "\"to\":\"c\""), "state 'c', which does not exist");
    refused("guard does not compile", with("x>1", "x>>>"), "does not compile");
    refused("unknown name in guard", with("x>1", "x>limit"), "unknown name 'limit'");
    refused("guard on unmonitored PV", with("x>1", "y>1"), "is not monitored");
    refused("guard with no PV", with("x>1", "1>0"), "uses no PV");
    refused("held without guard", with("{\"guard\":\"x>1\",\"to\":\"b\"}", "{\"after\":1,\"held\":1,\"to\":\"b\"}"),
            "\"held\" goes only with a \"guard\"");
    refused("two triggers", with("{\"guard\":\"x>1\",\"to\":\"b\"}", "{\"guard\":\"x>1\",\"after\":1,\"to\":\"b\"}"),
            "exactly one of");
    refused("bad time", with("{\"guard\":\"x>1\",\"to\":\"b\"}", "{\"after\":\"soon\",\"to\":\"b\"}"), "is not a time");
    refused("bad command name", with("{\"guard\":\"x>1\",\"to\":\"b\"}", "{\"command\":\"re set\",\"to\":\"b\"}"),
            "command name");
    refused("put to unknown PV", with("\"b\":{}", "\"b\":{\"entry\":[{\"put\":\"z\",\"value\":1}]}"), "'z', which is not in");
    refused("put without value", with("\"b\":{}", "\"b\":{\"entry\":[{\"put\":\"y\"}]}"), "exactly one of \"value\" or \"calc\"");
    refused("put with array value", with("\"b\":{}", "\"b\":{\"entry\":[{\"put\":\"y\",\"value\":[1]}]}"),
            "must be a number");
    refused("unregistered BSP function", with("\"b\":{}", "\"b\":{\"entry\":[{\"call\":\"nope\"}]}"),
            "not a registered BSP function");
    refused("action with two kinds", with("\"b\":{}", "\"b\":{\"entry\":[{\"log\":\"a\",\"get\":\"y\"}]}"), "exactly one of");
    refused("error names the state", with("\"b\":{}", "\"b\":{\"entry\":[{\"get\":\"q\"}]}"), "state b, entry action 1");
    refused("13 names in one guard",
            R"({"machine":"m","start":"a","on_disconnect":"a","pvs":{"a1":{"pv":"1","monitor":true},"a2":{"pv":"2","monitor":true},
            "a3":{"pv":"3","monitor":true},"a4":{"pv":"4","monitor":true},"a5":{"pv":"5","monitor":true},"a6":{"pv":"6","monitor":true},
            "a7":{"pv":"7","monitor":true},"a8":{"pv":"8","monitor":true},"a9":{"pv":"9","monitor":true},"a10":{"pv":"10","monitor":true},
            "a11":{"pv":"11","monitor":true},"a12":{"pv":"12","monitor":true},"a13":{"pv":"13","monitor":true}},
            "states":{"a":{"when":[{"guard":"a1+a2+a3+a4+a5+a6+a7+a8+a9+a10+a11+a12+a13>0","to":"a"}]}}})",
            "more than 12 PV names");
    refused("PV name is a calc word", with("\"y\":\"$(P=)Y\"", "\"max\":\"Y\""), "calc function name");
    refused("PV name with a dot", with("\"y\":\"$(P=)Y\"", "\"y.z\":\"Y\""), "only letters, digits and _");
    refused("PV entry not an object", with("\"y\":\"$(P=)Y\"", "\"y\":5"), "must be a PV name or an object");
    refused("bad queue", with("\"monitor\":true}", "\"monitor\":true,\"queue\":0}"), "\"queue\" must be");
    refused("no on_disconnect", with("\"on_disconnect\":\"a\",", ""), "no \"on_disconnect\"");
    {
        // a state with a put and no on_put_failure anywhere
        std::string j = with("\"on_put_failure\":\"a\",", "");
        const std::size_t p = j.find("\"b\":{}");
        j.replace(p, 6, "\"b\":{\"entry\":[{\"put\":\"y\",\"value\":1}]}");
        refused("no on_put_failure for a put", j, "no \"on_put_failure\"");
    }
    refused("two states with one name", with("\"b\":{}", "\"b\":{},\"b\":{}"), "appears twice");
    {
        Definition d;
        std::string e;
        check(!loadFile("/nonexistent/x.json", "", d, e) && e.find("cannot open") != std::string::npos, "missing file", e);
    }

    // ---- the example shipped in seq/ (argument: the seq directory) ----
    if(argc > 1)
    {
        Definition d;
        std::string e;
        const std::string path = std::string(argv[1]) + "/cav-turn-on.json";
        check(loadFile(path, "P=LLRF:CAV1:,NAME=cav1", d, e) && d.machine == "cav1-turn-on" && d.states.size() == 4 &&
                  d.status == "SEQ:cav1:" && d.pvs[4].pv == "ca://VAC:CAV1:OK",
              "seq/cav-turn-on.json loads", e);
    }

    std::printf("SeqLoaderTest: %s (%d checks)\n", g_failures ? "FAIL" : "PASS", g_checks);
    return g_failures ? 1 : 0;
}
