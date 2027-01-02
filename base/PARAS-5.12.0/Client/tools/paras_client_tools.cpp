// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file paras_client_tools.cpp
 * @brief PARAS command-line client tools, built on the PARAS client library.
 *
 * One program, called by the name of the tool (a hard link per name):
 *
 *   paras-caget     paras-caput     paras-camonitor     paras-cainfo      Channel Access
 *   paras-pvget     paras-pvput     paras-pvmonitor     paras-pvinfo      pvAccess
 *   paras-pvcall                                                         pvAccess RPC
 *
 * or as `paras-client \<tool> ...`. Names may carry "ca://" or "pva://" to
 * choose the protocol explicitly. The IOCs are found as by the EPICS tools
 * (EPICS_CA_ADDR_LIST, EPICS_PVA_ADDR_LIST, ...).
 *
 * Built when PARAS_CLIENT_TOOLS=y (make menuconfig: Clients and tools).
 */
#include "ParasClient.h"

#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <ctime>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#ifndef PARAS_VERSION_STRING
#define PARAS_VERSION_STRING "unknown"
#endif

using namespace paras::client;

namespace {

std::atomic<bool> g_stop(false);

/** @brief Ctrl-C: stop a monitor cleanly. */
void onSignal(int)
{
    g_stop = true;
}

/**
 * @brief The command line of a tool: which tool, protocol, timeout, output
 *        options and the arguments.
 */
struct Options
{
    std::string tool;        ///< get, put, monitor, info, call
    std::string protocol;    ///< ca or pva
    double timeout = 2.0;    ///< seconds to connect and to complete an operation
    bool terse = false;      ///< -t: the value only
    bool all = false;        ///< -a: time stamp and alarm
    bool json = false;       ///< -j: complete pvAccess value as JSON
    long count = -1;         ///< -c: monitor updates before exiting
    std::vector<std::string> args;
};

/* ---- formatting ---------------------------------------------------------------------- */

/**
 * @brief A number as the EPICS tools print it: whole numbers without decimals,
 *        others in full (`precision` is not used); nan and inf as such.
 */
std::string number(double v, int precision)
{
    char buf[64];
    if(std::isnan(v))
        return "nan";
    if(std::isinf(v))
        return v > 0 ? "inf" : "-inf";
    (void)precision;                       // the EPICS tools print the full value, not PREC digits
    if(v == std::floor(v) && std::fabs(v) < 1e15)
        std::snprintf(buf, sizeof buf, "%.0f", v);
    else
        std::snprintf(buf, sizeof buf, "%.10g", v);
    return buf;
}

/**
 * @brief `array`: the PV can hold several elements (waveform NELM > 1): printed
 *        with its element count, as caget does, even when it holds one or none.
 */
std::string valueText(const Value& v, const Display& d, bool array = false)
{
    switch(v.kind())
    {
    case Value::EMPTY:
        return "<no value>";
    case Value::ENUM:
    {
        const int i = v.index();
        const std::vector<std::string>& states = v.strings().empty() ? d.enumStrings : v.strings();
        if(i >= 0 && static_cast<std::size_t>(i) < states.size() && !states[i].empty())
            return states[i];
        return std::to_string(i);
    }
    case Value::STRING:
    {
        if(v.size() == 1 && !array)
            return v.strings()[0];
        std::string out = std::to_string(v.size());
        for(const std::string& s : v.strings())
            out += " " + s;
        return out;
    }
    case Value::NUMBER:
    default:
    {
        if(v.size() == 1 && !array)
            return number(v.numbers()[0], d.precision);
        std::string out = std::to_string(v.size());
        for(double x : v.numbers())
            out += " " + number(x, d.precision);
        return out;
    }
    }
}

/**
 * @brief A time stamp as local date and time with milliseconds ("\<undefined>"
 *        for none).
 */
std::string timeText(const TimeStamp& t)
{
    if(t.secondsPastEpoch <= 0)
        return "<undefined>";
    std::time_t s = static_cast<std::time_t>(t.secondsPastEpoch);
    std::tm tm;
    localtime_r(&s, &tm);
    char buf[64];
    std::strftime(buf, sizeof buf, "%Y-%m-%d %H:%M:%S", &tm);
    char out[80];
    std::snprintf(out, sizeof out, "%s.%03d", buf, static_cast<int>(t.nanoseconds / 1000000));
    return out;
}

/** @brief "NO_ALARM", "MINOR", "MAJOR" or "INVALID". */
const char* severityText(int s)
{
    static const char* names[] = {"NO_ALARM", "MINOR", "MAJOR", "INVALID"};
    return s >= 0 && s < 4 ? names[s] : "UNKNOWN";
}

/** @brief An alarm as "SEVERITY STATUS" (empty when there is none). */
std::string alarmText(const Alarm& a)
{
    if(a.severity == 0)
        return std::string();
    return std::string(" ") + (a.message.empty() ? "?" : a.message) + " " + severityText(a.severity);
}

/** @brief One line for get and monitor. */
void printReading(const Options& o, const std::string& name, const Data& d, bool withTime, bool array = false)
{
    if(o.json && !d.structure.empty())
    {
        if(o.terse)
            std::printf("%s\n", d.structure.toJson().c_str());
        else
            std::printf("%s %s\n", name.c_str(), d.structure.toJson().c_str());
        return;
    }
    if(d.value.empty() && !d.structure.empty())
    {
        /* A structure without a value field (group PV, NTTable ...): JSON. */
        std::printf("%s %s\n", name.c_str(), d.structure.toJson().c_str());
        return;
    }
    const std::string v = valueText(d.value, d.display, array);
    if(o.terse)
        std::printf("%s\n", v.c_str());
    else if(withTime)
        std::printf("%-30s %s %s%s\n", name.c_str(), timeText(d.time).c_str(), v.c_str(), alarmText(d.alarm).c_str());
    else
        std::printf("%-30s %s\n", name.c_str(), v.c_str());
    std::fflush(stdout);
}

/* ---- channels -------------------------------------------------------------------------- */

/** @brief `name` with the protocol prefix ("pva://X"), unless it has one. */
std::string qualified(const Options& o, const std::string& name)
{
    if(name.find("://") != std::string::npos)
        return name;
    return o.protocol + "://" + name;
}

/** @brief The name as printed: without the protocol prefix. */
std::string bare(const std::string& name)
{
    const std::size_t p = name.find("://");
    return p == std::string::npos ? name : name.substr(p + 3);
}

/**
 * @brief Wait until `done` is true or `seconds` pass.
 *
 * @return true when done
 */
bool waitFor(const std::function<bool()>& done, double seconds)
{
    const auto end = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
    while(!done())
    {
        if(g_stop || std::chrono::steady_clock::now() >= end)
            return done();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return true;
}

/**
 * @brief Wait for `ch` to connect.
 *
 * @return false after `timeout` seconds
 */
bool connect(const std::shared_ptr<Channel>& ch, double timeout)
{
    return waitFor([&]() { return ch->connected(); }, timeout);
}

/**
 * @brief One reading through a monitor: the first update carries value, alarm
 *        and time stamp (a CA get here returns value and metadata without the
 *        time).
 */
bool readTimed(const std::shared_ptr<Channel>& ch, double timeout, Data& out)
{
    /* The callback may still run after a timeout, from the client's
     * threads: it owns its state instead of pointing at this frame. */
    struct Reply { std::mutex m; bool done = false; Data data; };
    std::shared_ptr<Reply> r = std::make_shared<Reply>();
    std::shared_ptr<Subscription> sub = ch->monitor(kEventValue | kEventAlarm, [r](const Data& d) {
        std::lock_guard<std::mutex> l(r->m);
        if(!r->done)
        {
            r->data = d;
            r->done = true;
        }
    });
    const bool ok = waitFor([r]() { std::lock_guard<std::mutex> l(r->m); return r->done; }, timeout);
    if(sub)
        sub->cancel();
    if(ok)
    {
        std::lock_guard<std::mutex> l(r->m);
        out = r->data;
    }
    return ok;
}

/** @brief A GET that waits for the reply, up to timeout seconds. */
bool getNow(const std::shared_ptr<Channel>& ch, double timeout, Data& out, Status& status)
{
    struct Reply { std::mutex m; bool done = false; Status status; Data data; };
    std::shared_ptr<Reply> r = std::make_shared<Reply>();
    ch->get([r](const Status& s, const Data& d) {
        std::lock_guard<std::mutex> l(r->m);
        r->status = s;
        r->data = d;
        r->done = true;
    });
    const bool finished = waitFor([r]() { std::lock_guard<std::mutex> l(r->m); return r->done; }, timeout);
    if(!finished)
    {
        status = Status::error(-1, "timeout");
        return false;
    }
    std::lock_guard<std::mutex> l(r->m);
    status = r->status;
    out = r->data;
    return status.ok;
}

/* ---- tools ------------------------------------------------------------------------------- */

/**
 * @brief pget / caget-style: read each PV once and print it.
 *
 * @return the exit status
 */
int toolGet(Context& ctx, const Options& o)
{
    std::vector<std::shared_ptr<Channel> > chans;
    for(const std::string& n : o.args)
        chans.push_back(ctx.channel(qualified(o, n)));
    int rc = 0;
    for(std::size_t i = 0; i < chans.size(); ++i)
    {
        const std::string name = bare(o.args[i]);
        if(!connect(chans[i], o.timeout))
        {
            std::printf("%-30s *** not connected (no reply within %g s)\n", name.c_str(), o.timeout);
            rc = 1;
            continue;
        }
        Data d;
        Status s;
        const bool timed = o.all && chans[i]->protocol() == "ca";
        if(timed ? !readTimed(chans[i], o.timeout, d) : !getNow(chans[i], o.timeout, d, s))
        {
            std::printf("%-30s *** get failed: %s\n", name.c_str(), timed ? "no reading" : s.message.c_str());
            rc = 1;
            continue;
        }
        printReading(o, name, d, o.all || chans[i]->protocol() == "pva", chans[i]->elementCount() > 1);
    }
    return rc;
}

/**
 * @brief Array values may be written as separate words (1 2 3), comma separated
 *        (1,2,3) or JSON-style ([1,2,3], [1, 2, 3]); this splits them into
 *        words.
 *
 * Strings are kept as given.
 */
std::vector<std::string> splitArrayWords(const std::vector<std::string>& in)
{
    std::vector<std::string> out;
    for(const std::string& w : in)
    {
        std::string cur;
        for(char c : w)
        {
            if(c == '[' || c == ']' || c == ',' || c == ' ' || c == '\t')
            {
                if(!cur.empty()) { out.push_back(cur); cur.clear(); }
            }
            else
                cur += c;
        }
        if(!cur.empty()) out.push_back(cur);
    }
    return out;
}

/**
 * @brief Returns false (and the reason) when the words cannot be the channel's
 *        type: nothing is written then, unlike EPICS caput which would send
 *        text the server turns into 0.
 */
bool parseValue(const std::shared_ptr<Channel>& ch, const std::vector<std::string>& given, Value& out,
                std::string& error)
{
    const Display d = ch->display();
    const std::string type = ch->nativeType();
    const bool isEnum = !d.enumStrings.empty() || type.find("ENUM") != std::string::npos || type == "enum_t";
    const bool isString = type.find("STRING") != std::string::npos || type == "string" || type == "string[]";
    auto numeric = [](const std::string& w, double& v) {
        char* end = 0;
        v = std::strtod(w.c_str(), &end);
        return !w.empty() && end != w.c_str() && *end == '\0';
    };
    if(isString)
    {
        out = given.size() == 1 ? Value(given[0]) : Value(given);
        return true;
    }
    if(isEnum)
    {
        double v = 0;
        if(given.size() != 1)
        {
            error = "an enumerated PV takes one state (name or index)";
            return false;
        }
        if(numeric(given[0], v))
            out = Value::enumIndex(static_cast<int>(v), d.enumStrings);
        else
        {
            bool known = d.enumStrings.empty();
            for(const std::string& e : d.enumStrings) known = known || e == given[0];
            if(!known)
            {
                error = "'" + given[0] + "' is not a state of this PV";
                return false;
            }
            out = Value(given[0]);
        }
        return true;
    }
    const std::vector<std::string> words = splitArrayWords(given);
    if(words.empty())
    {
        error = "no value given";
        return false;
    }
    std::vector<double> nums;
    for(const std::string& w : words)
    {
        double v = 0;
        if(!numeric(w, v))
        {
            error = "'" + w + "' is not a number (arrays: 1 2 3, 1,2,3 or [1,2,3])";
            return false;
        }
        nums.push_back(v);
    }
    const bool array = given.size() > 1 || words.size() > 1 ||
                       given[0].find('[') != std::string::npos || type.find("[]") != std::string::npos ||
                       ch->elementCount() > 1;
    out = array ? Value(nums) : Value(nums[0]);
    return true;
}

/**
 * @brief caput/pvput: connect, write the value (or the named fields), and print
 *        the value before and after, as the EPICS tools do.
 */
int toolPut(Context& ctx, const Options& o)
{
    if(o.args.size() < 2)
    {
        std::fprintf(stderr, "usage: put needs a PV name and a value\n");
        return 2;
    }
    const std::string name = bare(o.args[0]);
    std::shared_ptr<Channel> ch = ctx.channel(qualified(o, o.args[0]));
    if(!connect(ch, o.timeout))
    {
        std::printf("%-30s *** not connected (no reply within %g s)\n", name.c_str(), o.timeout);
        return 1;
    }
    Data before, after;
    Status s;
    const bool hadOld = getNow(ch, o.timeout, before, s);
    Value v;
    std::string parseError;
    if(!parseValue(ch, std::vector<std::string>(o.args.begin() + 1, o.args.end()), v, parseError))
    {
        std::printf("%-30s *** not written: %s\n", name.c_str(), parseError.c_str());
        return 2;
    }
    if(ch->protocol() == "ca" && ch->elementCount() > 0 && v.size() > ch->elementCount())   // CA: the count is NELM
    {
        std::printf("%-30s *** not written: %zu elements, the channel holds %zu\n", name.c_str(), v.size(),
                    ch->elementCount());
        return 2;
    }
    struct Reply { std::mutex m; bool done = false; Status status; };
    std::shared_ptr<Reply> r = std::make_shared<Reply>();
    if(!ch->put(v, [r](const Status& st) { std::lock_guard<std::mutex> l(r->m); r->status = st; r->done = true; }))
    {
        std::printf("%-30s *** put failed: not connected\n", name.c_str());
        return 1;
    }
    if(!waitFor([r]() { std::lock_guard<std::mutex> l(r->m); return r->done; }, o.timeout))
    {
        std::printf("%-30s *** put not confirmed within %g s\n", name.c_str(), o.timeout);
        return 1;
    }
    Status ps;
    {
        std::lock_guard<std::mutex> l(r->m);
        ps = r->status;
    }
    if(!ps.ok)
    {
        std::printf("%-30s *** put refused: %s\n", name.c_str(), ps.message.c_str());
        return 1;
    }
    if(!getNow(ch, o.timeout, after, s))
    {
        std::printf("%-30s *** written, but the read-back failed: %s\n", name.c_str(), s.message.c_str());
        return 1;
    }
    if(o.terse)
    {
        std::printf("%s\n", valueText(after.value, after.display, ch->elementCount() > 1).c_str());
        return 0;
    }
    if(hadOld)
        std::printf("Old : %-30s %s\n", name.c_str(), valueText(before.value, before.display, ch->elementCount() > 1).c_str());
    std::printf("New : %-30s %s\n", name.c_str(), valueText(after.value, after.display, ch->elementCount() > 1).c_str());
    return 0;
}

/**
 * @brief camonitor/pvmonitor: one line per update until Ctrl-C.
 *
 * Callbacks run on the client's threads, so output is serialized here.
 */
int toolMonitor(Context& ctx, const Options& o)
{
    /* Callbacks run on the client's threads and can still arrive while the
     * context shuts down after this function returns (a disconnect, a last
     * update): they own the shared state instead of pointing at this frame. */
    struct Shared { std::mutex out; std::atomic<long> updates{0}; };
    std::shared_ptr<Shared> sh = std::make_shared<Shared>();
    std::shared_ptr<std::atomic<bool> > closing = std::make_shared<std::atomic<bool> >(false);
    std::vector<std::shared_ptr<Channel> > chans;
    std::vector<std::shared_ptr<Subscription> > subs;
    for(const std::string& n : o.args)
    {
        const std::string name = bare(n);
        std::shared_ptr<Channel> ch = ctx.channel(qualified(o, n));
        std::shared_ptr<bool> seen = std::make_shared<bool>(false);
        ch->onConnection([sh, name, seen, closing](bool up) {
            std::lock_guard<std::mutex> l(sh->out);
            if(!up && *seen && !closing->load())
            {
                std::printf("%-30s *** disconnected\n", name.c_str());
                std::fflush(stdout);
            }
            if(up)
                *seen = true;
        });
        const bool array = ch->elementCount() > 1;
        subs.push_back(ch->monitor(kEventValue | kEventAlarm, [sh, closing, o, name, array](const Data& d) {
            std::lock_guard<std::mutex> l(sh->out);
            if(closing->load())
                return;
            printReading(o, name, d, true, array);
            ++sh->updates;
        }));
        chans.push_back(ch);
    }
    /* Report what has not connected within the timeout, then keep waiting. */
    waitFor([&]() { for(auto& c : chans) if(!c->connected()) return false; return true; }, o.timeout);
    for(std::size_t i = 0; i < chans.size(); ++i)
        if(!chans[i]->connected())
        {
            std::lock_guard<std::mutex> l(sh->out);
            std::printf("%-30s *** not connected (still searching)\n", bare(o.args[i]).c_str());
            std::fflush(stdout);
        }
    while(!g_stop && (o.count < 0 || sh->updates.load() < o.count))
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    {
        std::lock_guard<std::mutex> l(sh->out);
        *closing = true;
    }
    for(auto& s : subs)
        if(s)
            s->cancel();
    return 0;
}

/** @brief The type tree, as pvinfo prints it. */
void printType(const Structure& s, const std::string& path, int indent)
{
    for(const std::string& f : s.fieldNames(path))
    {
        const std::string p = path.empty() ? f : path + "." + f;
        const std::string t = s.typeName(p);
        if(t == "structure")
        {
            const std::string id = s.typeId(p);
            std::printf("%*s%s %s\n", indent, "", id.empty() ? "structure" : id.c_str(), f.c_str());
            printType(s, p, indent + 4);
        }
        else
            std::printf("%*s%s %s\n", indent, "", t.c_str(), f.c_str());
    }
}

/**
 * @brief cainfo/pvinfo: connection state, protocol, security (TLS with the
 *        server and certificate status, or plain with the method), and the
 *        type.
 */
int toolInfo(Context& ctx, const Options& o)
{
    int rc = 0;
    for(const std::string& n : o.args)
    {
        const std::string name = bare(n);
        std::shared_ptr<Channel> ch = ctx.channel(qualified(o, n));
        if(!connect(ch, o.timeout))
        {
            std::printf("%s\n    State:            not connected (no reply within %g s)\n", name.c_str(), o.timeout);
            rc = 1;
            continue;
        }
        Data d;
        Status s;
        getNow(ch, o.timeout, d, s);
        const Display disp = ch->display();
        std::printf("%s\n", name.c_str());
        std::printf("    State:            connected (%s)\n", ch->protocol().c_str());
        if(ch->protocol() == "pva")
        {
            const ChannelSecurity sec = ch->security();
            if(sec.tls)
                std::printf("    Security:         TLS %s, server %s, certificate status %s\n",
                            sec.method.c_str(), sec.server.c_str(), sec.serverStatus.c_str());
            else
                std::printf("    Security:         plain (%s)\n", sec.method.empty() ? "anonymous" : sec.method.c_str());
        }
        std::printf("    Access:           %s\n", ch->writable() ? "read, write" : "read only");
        std::printf("    Native data type: %s\n", ch->nativeType().c_str());
        std::printf("    Element count:    %zu\n", ch->elementCount());
        if(!disp.units.empty())
            std::printf("    Units:            %s\n", disp.units.c_str());
        if(disp.precision >= 0)
            std::printf("    Precision:        %d\n", disp.precision);
        if(disp.lowDisplay < disp.highDisplay)
            std::printf("    Display limits:   %g .. %g\n", disp.lowDisplay, disp.highDisplay);
        if(disp.lowControl < disp.highControl)
            std::printf("    Control limits:   %g .. %g\n", disp.lowControl, disp.highControl);
        if(!std::isnan(disp.lowAlarm) && !std::isnan(disp.highAlarm) && disp.lowAlarm < disp.highAlarm)
            std::printf("    Alarm limits:     LOLO %g  LOW %g  HIGH %g  HIHI %g\n",
                        disp.lowAlarm, disp.lowWarning, disp.highWarning, disp.highAlarm);
        for(std::size_t i = 0; i < disp.enumStrings.size(); ++i)
            std::printf("    State %2zu:         %s\n", i, disp.enumStrings[i].c_str());
        if(!d.structure.empty())
        {
            std::printf("    Type:\n        %s\n", d.structure.typeId().empty() ? "structure" : d.structure.typeId().c_str());
            printType(d.structure, std::string(), 12);
        }
    }
    return rc;
}

/**
 * @brief pvcall SERVICE [name=value ...]: an RPC with the arguments as an NTURI
 *        query, printing the result.
 */
int toolCall(Context& ctx, const Options& o)
{
    if(o.args.empty())
    {
        std::fprintf(stderr, "usage: pvcall SERVICE [name=value ...]\n");
        return 2;
    }
    const std::string service = bare(o.args[0]);
    std::shared_ptr<Channel> ch = ctx.channel("pva://" + service);
    if(!connect(ch, o.timeout))
    {
        std::printf("%-30s *** not connected (no reply within %g s)\n", service.c_str(), o.timeout);
        return 1;
    }
    Structure args = Structure::create("epics:nt/NTURI:1.0");
    args.set("scheme", Value("pva")).set("path", Value(service));
    for(std::size_t i = 1; i < o.args.size(); ++i)
    {
        const std::size_t eq = o.args[i].find('=');
        if(eq == std::string::npos || eq == 0)
        {
            std::fprintf(stderr, "argument '%s': expected name=value\n", o.args[i].c_str());
            return 2;
        }
        args.set("query." + o.args[i].substr(0, eq), Value(o.args[i].substr(eq + 1)));
    }
    struct Reply { std::mutex m; bool done = false; Status status; Structure result; };
    std::shared_ptr<Reply> reply = std::make_shared<Reply>();
    ch->rpc(args, [reply](const Status& s, const Structure& r) {
        std::lock_guard<std::mutex> l(reply->m);
        reply->status = s;
        reply->result = r;
        reply->done = true;
    });
    if(!waitFor([reply]() { std::lock_guard<std::mutex> l(reply->m); return reply->done; }, o.timeout))
    {
        std::printf("%-30s *** no reply within %g s\n", service.c_str(), o.timeout);
        return 1;
    }
    Status st;
    Structure result;
    {
        std::lock_guard<std::mutex> l(reply->m);
        st = reply->status;
        result = reply->result;
    }
    if(!st.ok)
    {
        std::printf("%-30s *** %s\n", service.c_str(), st.message.c_str());
        return 1;
    }
    if(!o.json && result.has("value"))
        std::printf("%s\n", valueText(result.value("value"), Display()).c_str());
    else
        std::printf("%s\n", result.toJson().c_str());
    return 0;
}

/* ---- command line ------------------------------------------------------------------------ */

/** @brief Print the usage of tool `o.tool`. */
void usage(const Options& o, const char* prog)
{
    const bool pva = o.protocol == "pva";
    if(o.tool == "get")
        std::printf("usage: %s [-w sec] [-t] [-a]%s PV ...\n"
                    "  read PVs once over %s\n"
                    "  -t value only   -a with time stamp and alarm%s   -w seconds to wait (default 2)\n",
                    prog, pva ? " [-j]" : "", pva ? "pvAccess" : "Channel Access", pva ? "   -j complete value as JSON" : "");
    else if(o.tool == "put")
        std::printf("usage: %s [-w sec] [-t] PV value [value ...]\n"
                    "  write a PV over %s and print the old and new values\n"
                    "  enums: a state name or index; several values: an array   -t new value only\n",
                    prog, pva ? "pvAccess" : "Channel Access");
    else if(o.tool == "monitor")
        std::printf("usage: %s [-w sec] [-t] [-c count]%s PV ...\n"
                    "  print every update over %s until Ctrl-C (or count updates)\n",
                    prog, pva ? " [-j]" : "", pva ? "pvAccess" : "Channel Access");
    else if(o.tool == "info")
        std::printf("usage: %s [-w sec] PV ...\n  type, access, element count, units, limits, enum states%s\n",
                    prog, pva ? ", structure" : "");
    else if(o.tool == "call")
        std::printf("usage: %s [-w sec] [-j] SERVICE [name=value ...]\n"
                    "  call a pvAccess RPC service with an NTURI query, as pvcall\n", prog);
    else
        std::printf("usage: paras-client TOOL [options] ...\n"
                    "  TOOL: caget caput camonitor cainfo pvget pvput pvmonitor pvinfo pvcall\n"
                    "  (also installed as paras-caget, paras-pvget, ...)\n");
    std::printf("  The IOCs are found with EPICS_CA_ADDR_LIST / EPICS_PVA_ADDR_LIST and related variables;\n"
                "  names may carry ca:// or pva://. PARAS %s\n", PARAS_VERSION_STRING);
}

/**
 * @brief Which tool and protocol from the name the program was called by
 *        ("paras-caget" -> get over CA ...).
 */
bool selectTool(const std::string& word, Options& o)
{
    std::string w = word;
    if(w.compare(0, 6, "paras-") == 0)
        w = w.substr(6);
    struct { const char* name; const char* tool; const char* protocol; } table[] = {
        {"caget", "get", "ca"},         {"caput", "put", "ca"},         {"camonitor", "monitor", "ca"},
        {"cainfo", "info", "ca"},       {"pvget", "get", "pva"},        {"pvput", "put", "pva"},
        {"pvmonitor", "monitor", "pva"}, {"pvinfo", "info", "pva"},     {"pvcall", "call", "pva"},
    };
    for(const auto& t : table)
        if(w == t.name)
        {
            o.tool = t.tool;
            o.protocol = t.protocol;
            return true;
        }
    return false;
}

} // namespace

/**
 * @brief The client tools in one program; the name it is called by (or the
 *        first argument) picks the tool: get, put, monitor, info, call.
 */
int main(int argc, char** argv)
{
    Options o;
    const char* slash = std::strrchr(argv[0], '/');
    std::string prog = slash ? slash + 1 : argv[0];
    int i = 1;
    if(!selectTool(prog, o))
    {
        if(argc < 2 || !selectTool(argv[1], o))
        {
            usage(o, prog.c_str());
            return argc < 2 ? 2 : (std::strcmp(argv[1], "-h") == 0 || std::strcmp(argv[1], "--help") == 0 ? 0 : 2);
        }
        prog = std::string("paras-") + (argv[1][0] == 'p' && std::strncmp(argv[1], "paras-", 6) == 0 ? argv[1] + 6 : argv[1]);
        i = 2;
    }
    for(; i < argc; ++i)
    {
        const std::string a = argv[i];
        if(a == "-h" || a == "--help")
        {
            usage(o, prog.c_str());
            return 0;
        }
        if(a == "-V" || a == "--version")
        {
            std::printf("PARAS %s\n", PARAS_VERSION_STRING);
            return 0;
        }
        if(a == "-t")
            o.terse = true;
        else if(a == "-a")
            o.all = true;
        else if(a == "-j")
            o.json = true;
        else if((a == "-w" || a == "-c") && i + 1 < argc)
        {
            const double v = std::atof(argv[++i]);
            if(a == "-w")
                o.timeout = v > 0 ? v : o.timeout;
            else
                o.count = static_cast<long>(v);
        }
        else if(a.size() > 1 && a[0] == '-' && o.args.empty() && !(a.size() > 1 && (std::isdigit(static_cast<unsigned char>(a[1])) || a[1] == '.')))
        {
            std::fprintf(stderr, "%s: unknown option %s\n", prog.c_str(), a.c_str());
            usage(o, prog.c_str());
            return 2;
        }
        else
            o.args.push_back(a);
    }
    if(o.args.empty())
    {
        usage(o, prog.c_str());
        return 2;
    }
    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);

    int rc = 0;
    {
        Context ctx;
        if(o.tool == "get")
            rc = toolGet(ctx, o);
        else if(o.tool == "put")
            rc = toolPut(ctx, o);
        else if(o.tool == "monitor")
            rc = toolMonitor(ctx, o);
        else if(o.tool == "info")
            rc = toolInfo(ctx, o);
        else
            rc = toolCall(ctx, o);
    }
    return rc;
}
