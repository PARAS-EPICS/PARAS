// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file SeqRun.cpp
 * @brief Run control: loading sequence files (SequenceLoader) and running them
 *        step by step (Runner).
 *
 * See SeqRun.h for the step kinds and controls.
 *
 * A step goes through startStep() once, then pollStep() on each wake of
 * the engine task until it completes (completeStep) or fails (stepFailed).
 * Nothing here blocks: a step that waits (for a state, a guard, a put
 * completion, a delay) just returns and is polled again on the next wake.
 */
/*
 * SeqRun.cpp: run sequences and run control (SeqRun.h).
 */
#include "SeqRun.h"

#include "SeqClientBackend.h"
#include "SeqLoader.h"
#include "Client/ParasClient.h"
#include "Json.h"
#include "OSALMutex.h"
#include "OSALTime.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <sstream>

namespace pseq {

using pva::osal::LockGuard;

/* ---- sequence files --------------------------------------------------------- */

namespace {

/** @brief `s` without leading and trailing blanks. */
std::string trim(const std::string& s)
{
    std::size_t a = 0, b = s.size();
    while(a < b && std::isspace(static_cast<unsigned char>(s[a])))
        ++a;
    while(b > a && std::isspace(static_cast<unsigned char>(s[b - 1])))
        --b;
    return s.substr(a, b - a);
}

/** @brief `s` split into words at blanks. */
std::vector<std::string> words(const std::string& s)
{
    std::vector<std::string> out;
    std::string w;
    for(std::size_t i = 0; i <= s.size(); ++i)
    {
        const char c = i < s.size() ? s[i] : ' ';
        if(std::isspace(static_cast<unsigned char>(c)) || c == ',')
        {
            if(!w.empty())
                out.push_back(w);
            w.clear();
        }
        else
            w += c;
    }
    return out;
}

/* Loop variables: "{R}" in the steps of a "for" group. */
/**
 * @brief Replaces {R} by the loop variable's current value inside a "for"
 *        group, e.g. "cav-{R}:" -> "cav-M1R1:".
 *
 * Different from $(R) macros, which are expanded once for the whole file before
 * parsing.
 */
std::string substitute(const std::string& text, const std::map<std::string, std::string>& vars)
{
    std::string out = text;
    for(std::map<std::string, std::string>::const_iterator it = vars.begin(); it != vars.end(); ++it)
    {
        const std::string key = "{" + it->first + "}";
        std::size_t p = 0;
        while((p = out.find(key, p)) != std::string::npos)
        {
            out.replace(p, key.size(), it->second);
            p += it->second.size();
        }
    }
    return out;
}

/**
 * @brief Reads a sequence file (JSON): steps and groups of steps with their
 *        variables.
 */
class SequenceLoader
{
public:
    /** @brief A loader filling `out`; `exists` checks machine names. */
    SequenceLoader(SequenceDef& out, std::string& error, const std::function<bool(const std::string&)>& exists)
        : out_(out), error_(error), exists_(exists) {}

    /** @brief The whole file: name, doc, variables and steps. */
    bool load(const paras::JsonValue& root)
    {
        if(root.type != paras::JsonValue::OBJECT)
            return fail("", "the file must be a JSON object");
        for(std::size_t i = 0; i < root.members.size(); ++i)
        {
            const std::string& k = root.members[i].first;
            if(k != "sequence" && k != "doc" && k != "steps")
                return fail("", "unknown key '" + k + "' (sequence, doc, steps)");
        }
        const paras::JsonValue* name = root.get("sequence");
        if(!name || name->type != paras::JsonValue::STRING || trim(name->text).empty())
            return fail("", "\"sequence\" (its name) is missing");
        out_.name = trim(name->text);
        if(const paras::JsonValue* d = root.get("doc"))
            out_.doc = d->text;
        const paras::JsonValue* steps = root.get("steps");
        if(!steps || steps->type != paras::JsonValue::ARRAY || steps->items.empty())
            return fail("", "\"steps\" must be a non-empty array");
        if(!loadSteps(*steps, "", std::map<std::string, std::string>()))
            return false;
        std::set<std::string> seen;
        for(std::size_t i = 0; i < out_.steps.size(); ++i)
            if(!seen.insert(out_.steps[i].path).second)
                return fail(out_.steps[i].path, "two steps have this path: give them different names");
        return true;
    }

private:
    SequenceDef& out_;
    std::string& error_;
    std::function<bool(const std::string&)> exists_;

    /**
     * @brief Record the error `what` at step `where`.
     *
     * @return false
     */
    bool fail(const std::string& where, const std::string& what)
    {
        error_ = out_.source + ": " + (where.empty() ? "" : "step " + where + ": ") + what;
        return false;
    }

    /**
     * @brief The string `key` of `v`, with the variables replaced.
     *
     * @return false when absent
     */
    static bool str(const paras::JsonValue& v, const char* key, std::string& out,
                    const std::map<std::string, std::string>& vars)
    {
        const paras::JsonValue* x = v.get(key);
        if(!x)
            return false;
        if(x->type == paras::JsonValue::STRING)
            out = substitute(x->text, vars);
        else if(x->type == paras::JsonValue::NUMBER)
        {
            std::ostringstream o;
            o << x->number;
            out = o.str();
        }
        else
            return false;
        return true;
    }

    /**
     * @brief The duration `key` of `v`; `ok` false when it is not a duration.
     */
    bool duration(const paras::JsonValue& v, const char* key, const std::string& path,
                  const std::map<std::string, std::string>& vars, int64_t& ms, bool& ok)
    {
        std::string text;
        ok = true;
        if(!str(v, key, text, vars))
            return false;
        if(!parseDuration(text, ms) || ms < 0)
        {
            ok = fail(path, std::string("\"") + key + "\": '" + text + "' is not a duration (\"2 s\", \"500 ms\")");
            return false;
        }
        return true;
    }

    /** @brief Every step of `arr`, with path prefix `prefix`. */
    bool loadSteps(const paras::JsonValue& arr, const std::string& prefix, const std::map<std::string, std::string>& vars)
    {
        for(std::size_t i = 0; i < arr.items.size(); ++i)
        {
            const paras::JsonValue& v = arr.items[i];
            if(v.type != paras::JsonValue::OBJECT)
                return fail(prefix, "a step must be a JSON object");
            if(v.get("group"))
            {
                if(!loadGroup(v, prefix, vars))
                    return false;
            }
            else if(!loadStep(v, prefix, vars))
                return false;
        }
        return true;
    }

    /**
     * @brief A group: its steps with the group's variables, under its name.
     */
    bool loadGroup(const paras::JsonValue& v, const std::string& prefix, const std::map<std::string, std::string>& vars)
    {
        std::string name;
        str(v, "group", name, vars);
        name = trim(name);
        if(name.empty() || name.find('/') != std::string::npos)
            return fail(prefix, "a group needs a name without '/'");
        for(std::size_t i = 0; i < v.members.size(); ++i)
        {
            const std::string& k = v.members[i].first;
            if(k != "group" && k != "doc" && k != "for" && k != "in" && k != "steps")
                return fail(prefix + name, "unknown key '" + k + "' in a group (group, doc, for, in, steps)");
        }
        const paras::JsonValue* steps = v.get("steps");
        if(!steps || steps->type != paras::JsonValue::ARRAY || steps->items.empty())
            return fail(prefix + name, "a group needs \"steps\"");
        const std::string path = prefix + name + "/";
        std::string var, list;
        const bool hasFor = str(v, "for", var, vars);
        const bool hasIn = str(v, "in", list, vars);
        if(hasFor != hasIn)
            return fail(prefix + name, "\"for\" and \"in\" go together: \"for\": \"R\", \"in\": \"SB M1R1 M1R2\"");
        if(!hasFor)
            return loadSteps(*steps, path, vars);
        var = trim(var);
        if(var.empty() || var.find_first_of("{}/ ") != std::string::npos)
            return fail(prefix + name, "\"for\" names a variable, used as {" + var + "} in the steps");
        const std::vector<std::string> values = words(list);
        if(values.empty())
            return fail(prefix + name, "\"in\" is empty");
        for(std::size_t i = 0; i < values.size(); ++i)
        {
            if(values[i].find('/') != std::string::npos)
                return fail(prefix + name, "a value of \"in\" has '/': '" + values[i] + "'");
            std::map<std::string, std::string> inner = vars;
            inner[var] = values[i];
            if(!loadSteps(*steps, path + values[i] + "/", inner))
                return false;
        }
        return true;
    }

    /**
     * @brief One step: its kind (command, wait, check, put, delay, log) and
     *        options.
     */
    bool loadStep(const paras::JsonValue& v, const std::string& prefix, const std::map<std::string, std::string>& vars)
    {
        static const char* const keys[] = {"name", "doc", "machine", "command", "expect", "wait", "check", "pvs",
                                           "held", "timeout", "warn_after", "on_error", "put", "value", "text",
                                           "delay", "log"};
        StepDef s;
        std::string name;
        str(v, "name", name, vars);
        name = trim(name);
        if(name.empty() || name.find('/') != std::string::npos)
            return fail(prefix, "a step needs a \"name\" without '/'");
        s.path = prefix + name;
        for(std::size_t i = 0; i < v.members.size(); ++i)
        {
            bool known = false;
            for(std::size_t k = 0; k < sizeof keys / sizeof keys[0]; ++k)
                known = known || v.members[i].first == keys[k];
            if(!known)
                return fail(s.path, "unknown key '" + v.members[i].first + "'");
        }
        str(v, "doc", s.doc, vars);
        int kinds = 0;
        std::string tmp;
        if(v.get("machine")) { s.kind = StepDef::COMMAND; ++kinds; }
        if(v.get("wait")) { s.kind = StepDef::WAIT; ++kinds; }
        if(v.get("check")) { s.kind = StepDef::CHECK; ++kinds; }
        if(v.get("put")) { s.kind = StepDef::PUT; ++kinds; }
        if(v.get("delay")) { s.kind = StepDef::DELAY; ++kinds; }
        if(v.get("log")) { s.kind = StepDef::LOG; ++kinds; }
        if(kinds != 1)
            return fail(s.path, "give exactly one of machine (with command and/or expect), wait, check, put, delay, log");

        std::string onError = "pause";
        str(v, "on_error", onError, vars);
        if(onError == "pause") s.onError = StepDef::PAUSE;
        else if(onError == "skip") s.onError = StepDef::SKIP;
        else if(onError == "stop") s.onError = StepDef::STOP;
        else return fail(s.path, "\"on_error\" is pause, skip or stop, not '" + onError + "'");

        s.timeoutMs = s.kind == StepDef::WAIT ? 60000 : s.kind == StepDef::CHECK ? 5000 : 10000;
        bool ok = true;
        duration(v, "timeout", s.path, vars, s.timeoutMs, ok);
        if(!ok) return false;
        duration(v, "warn_after", s.path, vars, s.warnAfterMs, ok);
        if(!ok) return false;
        if(v.get("held") && s.kind != StepDef::WAIT)
            return fail(s.path, "\"held\" belongs to a wait step");
        duration(v, "held", s.path, vars, s.heldMs, ok);
        if(!ok) return false;
        if(v.get("pvs") && s.kind != StepDef::WAIT && s.kind != StepDef::CHECK)
            return fail(s.path, "\"pvs\" belongs to a wait or check step");

        switch(s.kind)
        {
        case StepDef::COMMAND:
            if(!str(v, "machine", s.machine, vars) || trim(s.machine).empty())
                return fail(s.path, "a command step needs \"machine\"");
            str(v, "command", s.command, vars);
            str(v, "expect", s.expect, vars);
            if(trim(s.command).empty() && trim(s.expect).empty())
                return fail(s.path, "a machine step sends a \"command\", waits for an \"expect\"ed state, or both");
            if(exists_ && !exists_(s.machine))
                return fail(s.path, "machine '" + s.machine + "' is not loaded (seqShow lists the machines)");
            break;
        case StepDef::WAIT:
        case StepDef::CHECK:
        {
            std::string text;
            str(v, s.kind == StepDef::WAIT ? "wait" : "check", text, vars);
            s.pvs = std::make_shared<Definition>();
            s.pvs->machine = s.path;
            const paras::JsonValue* pvs = v.get("pvs");
            if(!pvs || pvs->type != paras::JsonValue::OBJECT || pvs->members.empty())
                return fail(s.path, "\"pvs\" names the PVs of the guard: {\"amp\": \"M1R1:LLRF:AMPER\"}");
            for(std::size_t i = 0; i < pvs->members.size(); ++i)
            {
                PvSpec p;
                p.name = pvs->members[i].first;
                if(pvs->members[i].second.type != paras::JsonValue::STRING)
                    return fail(s.path, "PV '" + p.name + "': give its name as a string");
                p.pv = trim(substitute(pvs->members[i].second.text, vars));
                p.monitor = true;
                s.pvs->pvs.push_back(p);
            }
            std::string why;
            if(!compileExpression(*s.pvs, text, true, s.guard, why))
                return fail(s.path, why);
            break;
        }
        case StepDef::PUT:
        {
            str(v, "put", s.pv, vars);
            s.pv = trim(s.pv);
            const paras::JsonValue* value = v.get("value");
            const paras::JsonValue* text = v.get("text");
            if(s.pv.empty() || (value != 0) == (text != 0))
                return fail(s.path, "a put step needs the PV and one of \"value\" (a number) or \"text\"");
            if(value)
            {
                if(value->type != paras::JsonValue::NUMBER)
                    return fail(s.path, "\"value\" must be a number (\"text\" for a string)");
                s.number = value->number;
            }
            else
            {
                s.isString = true;
                str(v, "text", s.text, vars);
            }
            break;
        }
        case StepDef::DELAY:
            duration(v, "delay", s.path, vars, s.delayMs, ok);
            if(!ok) return false;
            break;
        case StepDef::LOG:
            str(v, "log", s.text, vars);
            break;
        }
        out_.steps.push_back(s);
        return true;
    }
};

} // namespace

std::string StepDef::describe() const
{
    std::ostringstream o;
    switch(kind)
    {
    case COMMAND:
        if(command.empty())
            o << machine << " in " << expect;
        else
            o << machine << " <- " << command << (expect.empty() ? "" : ", expect " + expect);
        break;
    case WAIT:
    case CHECK:
    {
        std::string t = guard.text;
        for(std::size_t i = 0; i < pvs->pvs.size(); ++i)
        {
            // show the PV names, not the short ones: "M1R1:LLRF:AMPER > 0.18"
            const std::string& n = pvs->pvs[i].name;
            std::size_t p = 0;
            while((p = t.find(n, p)) != std::string::npos)
            {
                const bool left = p == 0 || !(std::isalnum(static_cast<unsigned char>(t[p - 1])) || t[p - 1] == '_');
                const std::size_t e = p + n.size();
                const bool right = e >= t.size() || !(std::isalnum(static_cast<unsigned char>(t[e])) || t[e] == '_');
                if(left && right)
                {
                    t.replace(p, n.size(), pvs->pvs[i].pv);
                    p += pvs->pvs[i].pv.size();
                }
                else
                    p = e;
            }
        }
        o << t;
        if(kind == WAIT && heldMs > 0)
            o << " held " << heldMs / 1000.0 << " s";
        break;
    }
    case PUT:
        o << "put " << pv << " " << (isString ? "\"" + text + "\"" : "");
        if(!isString)
            o << number;
        break;
    case DELAY:
        o << "delay " << delayMs / 1000.0 << " s";
        break;
    case LOG:
        o << "log \"" << text << "\"";
        break;
    }
    return o.str();
}

bool loadSequence(const std::string& path, const std::string& macros, SequenceDef& out, std::string& error,
                  const std::function<bool(const std::string&)>& machineExists)
{
    out = SequenceDef();
    out.source = path;
    std::ifstream file(path.c_str());
    if(!file)
    {
        error = path + ": cannot open the file";
        return false;
    }
    std::ostringstream text;
    text << file.rdbuf();
    std::string expanded, seq;
    if(!expandMacros(text.str(), path, macros, expanded, seq, error))
        return false;
    paras::JsonValue root;
    std::string jsonError;
    if(!paras::parseJson(expanded, root, jsonError))
    {
        error = path + ": not valid JSON: " + jsonError;
        return false;
    }
    SequenceLoader loader(out, error, machineExists);
    return loader.load(root);
}

/* ---- PVs of a run ----------------------------------------------------------------- */

/**
 * @brief A PV used by a run's wait, check or put steps, connected once and kept
 *        for later runs.
 *
 * The client's callbacks update it under its own mutex; the runner reads it
 * from the engine task.
 */
struct Runner::Pv
{
    std::string name;
    std::shared_ptr<paras::client::Channel> channel;
    std::shared_ptr<paras::client::Subscription> subscription;
    pva::osal::IMutex* mutex;
    bool connected = false, hasValue = false;
    double number = 0;
    std::string text;
    /** @brief the last put: its completion */
    bool putDone = false, putOk = false;
    std::string putMessage;
    uint64_t putToken = 0;
    /** @brief A mutex. */
    Pv() : mutex(pva::osal::createMutex()) {}
    /** @brief Frees the mutex. */
    ~Pv() { delete mutex; }
};

/**
 * @brief Find the PV, or connect and monitor it now.
 *
 * A step names PVs as the file gives them; the first use starts the connection,
 * and the step polls until it is connected and has a value.
 */
std::shared_ptr<Runner::Pv> Runner::pv(const std::string& name)
{
    std::map<std::string, std::shared_ptr<Pv> >::iterator it = pvs_.find(name);
    if(it != pvs_.end())
        return it->second;
    std::shared_ptr<Pv> p = std::make_shared<Pv>();
    p->name = name;
    PvSpec spec;
    spec.pv = name;
    std::string channelName, field;
    bool pva = true;
    resolvePv(spec, channelName, field, pva);
    p->channel = clientContext().channel(channelName);
    std::weak_ptr<Pv> weak = p;
    p->channel->onConnection([weak](bool up) {
        if(std::shared_ptr<Pv> s = weak.lock())
        {
            LockGuard g(*s->mutex);
            s->connected = up;
            if(!up)
                s->hasValue = false;
        }
    });
    p->subscription = p->channel->monitor(paras::client::kEventValue | paras::client::kEventAlarm,
        [weak](const paras::client::Data& d) {
            if(std::shared_ptr<Pv> s = weak.lock())
            {
                const PvData v = toPvData(d, std::string());
                LockGuard g(*s->mutex);
                s->hasValue = v.hasValue;
                s->number = v.number;
                s->text = v.text;
            }
        });
    pvs_[name] = p;
    return p;
}

/* ---- runner ------------------------------------------------------------------------- */

/** @brief A runner using `machines` and `clock`, idle. */
Runner::Runner(IMachines& machines, IClock& clock)
    : machines_(machines), clock_(clock), mutex_(pva::osal::createMutex()), configured_(false), haveRun_(false),
      phase_(IDLE), index_(0), stepStarted_(false), stepOnce_(false), pauseRequested_(false), skipBreakOnce_(false),
      stepStartMs_(0), heldSinceMs_(-1), commandSent_(false), putDone_(false), putOk_(false), guardShownMs_(0),
      dayCounter_(0)
{
}

/** @brief Frees the mutex. */
Runner::~Runner()
{
    delete mutex_;
}

void Runner::configure(const std::string& idName, const std::string& sequenceDir)
{
    LockGuard g(*mutex_);
    idName_ = idName;
    dir_ = sequenceDir;
    configured_ = true;
}

/** @brief Milliseconds from the runner's clock. */
int64_t Runner::nowMs() const
{
    return static_cast<int64_t>(clock_.nowUs() / 1000);
}

/** @brief The local time in `format`, or "" when the clock is not set. */
static std::string localTime(const char* format)
{
    pva::osal::TimeStamp t;
    if(!pva::osal::getCurrentTime(t))
        return std::string();
    const std::time_t s = static_cast<std::time_t>(t.secondsPastEpoch);
    std::tm tm;
    localtime_r(&s, &tm);
    char text[64];
    std::strftime(text, sizeof text, format, &tm);
    return text;
}

/**
 * @brief A new run ID: today's date and a two-digit counter that restarts each
 *        day.
 */
std::string Runner::newId()
{
    const std::string day = localTime("%Y-%m-%d");
    if(day != lastDay_)
    {
        lastDay_ = day;
        dayCounter_ = 0;
    }
    char n[16];
    std::snprintf(n, sizeof n, "%02d", ++dayCounter_);
    return idName_ + "-" + day + "-" + n;
}

/** @brief Add a time-stamped line to the log (the last 64 are kept). */
void Runner::logLine(const std::string& text)
{
    log_.push_back(localTime("%H:%M:%S") + " " + text);
    while(log_.size() > 64)
        log_.pop_front();
}

/** @brief A duration as text: "12.3 s", or "N min N s" from a minute. */
std::string Runner::seconds(int64_t ms)
{
    char t[32];
    if(ms < 60000)
        std::snprintf(t, sizeof t, "%.1f s", ms / 1000.0);
    else
        std::snprintf(t, sizeof t, "%d min %d s", static_cast<int>(ms / 60000), static_cast<int>(ms % 60000 / 1000));
    return t;
}

const Runner::Run* Runner::previewLocked() const
{
    if(haveRun_ && phase_ != FINISHED)
        return nullptr;
    const std::size_t next = haveRun_ ? 1u : 0u;
    return next < queue_.size() ? &queue_[next] : nullptr;
}

/**
 * @brief The index of step `path` in the current (or previewed) run, or -1.
 */
int Runner::indexOf(const std::string& path) const
{
    const Run* p = previewLocked();
    if(!p && !haveRun_)
        return -1;
    const SequenceDef& s = p ? *p->seq : *queue_.front().seq;
    for(std::size_t i = 0; i < s.steps.size(); ++i)
        if(s.steps[i].path == path)
            return static_cast<int>(i);
    return -1;
}

/**
 * @brief Queue a run: "SEQ [macros]" from `who`.
 *
 * @return false with `error` when it cannot load
 */
bool Runner::add(const std::string& request, const std::string& who, std::string& error)
{
    const std::vector<std::string> w = words(request);
    if(w.empty())
    {
        error = "QUEUE:ADD needs \"sequence [macros]\"";
        return false;
    }
    std::string name = w[0], macros;
    {
        const std::size_t p = trim(request).find_first_of(" \t");
        if(p != std::string::npos)
            macros = trim(trim(request).substr(p));
    }
    std::string dir;
    {
        LockGuard g(*mutex_);
        if(!configured_)
        {
            error = "no run control: seqRunSetup was not in the start-up script";
            return false;
        }
        dir = dir_;
    }
    if(name.find('/') != std::string::npos || name.find("..") != std::string::npos)
    {
        error = "a sequence is named by its file in " + dir + ", without '/'";
        return false;
    }
    if(name.size() > 5 && name.compare(name.size() - 5, 5, ".json") == 0)
        name.erase(name.size() - 5);
    std::shared_ptr<SequenceDef> seq = std::make_shared<SequenceDef>();
    IMachines& m = machines_;
    if(!loadSequence(dir + "/" + name + ".json", macros, *seq, error,
                     [&m](const std::string& machine) { return m.exists(machine); }))
        return false;
    {
        LockGuard g(*mutex_);
        Run r;
        r.id = newId();
        r.seqName = seq->name;
        r.macros = macros;
        r.who = who;
        r.start = "queued " + localTime("%H:%M");
        r.seq = seq;
        queue_.push_back(r);
        logLine(r.id + " " + r.seqName + (macros.empty() ? "" : " (" + macros + ")") + " queued by " + who);
    }
    publish();
    return true;
}

/**
 * @brief Remove a waiting run by ID.
 *
 * @return false with `error` when there is none or it is running
 */
bool Runner::remove(const std::string& id, std::string& error)
{
    {
        LockGuard g(*mutex_);
        const std::string want = trim(id);
        std::size_t i = 0;
        while(i < queue_.size() && queue_[i].id != want)
            ++i;
        if(i == queue_.size())
        {
            error = "no run '" + want + "' in the queue";
            return false;
        }
        if(i == 0 && haveRun_ && phase_ != FINISHED)
        {
            error = want + " is the current run: stop it first";
            return false;
        }
        logLine(want + " removed from the queue");
        const Run* before = previewLocked();
        if(before && before->id == want)
            breaks_.clear();                // they were set on the run shown before Start
        queue_.erase(queue_.begin() + static_cast<std::ptrdiff_t>(i));
        if(i == 0 && haveRun_)
        {
            haveRun_ = false;
            phase_ = IDLE;
            msg_.clear();
        }
    }
    publish();
    return true;
}

/**
 * @brief The controls allowed now (start, pause, resume, stop, skip, ...).
 *
 * Called with the mutex held.
 */
std::vector<std::string> Runner::allowedLocked() const
{
    std::vector<std::string> a;
    const bool waiting = queue_.size() > (haveRun_ ? 1u : 0u);
    if(!haveRun_ || phase_ == FINISHED || phase_ == IDLE)
    {
        if(waiting)
        {
            a.push_back("start");
            a.push_back("break");           // on the next run, shown before Start
            a.push_back("clear");
        }
        return a;
    }
    if(phase_ == RUNNING)
    {
        a.push_back("pause");
        a.push_back("break");
        a.push_back("clear");
        a.push_back("stop");
        return a;
    }
    // PAUSED
    const Run& r = queue_.front();
    const bool failed = index_ < r.steps.size() && r.steps[index_].result == "Error";
    if(!failed)
    {
        a.push_back("resume");
        a.push_back("step");
    }
    if(index_ < r.steps.size())
        a.push_back("skip");
    if(failed)
        a.push_back("retry");
    a.push_back("break");
    a.push_back("clear");
    a.push_back("from");
    a.push_back("stop");
    return a;
}

/**
 * @brief Start the next queued run, dropping the finished one.
 *
 * @return false when none is waiting
 */
bool Runner::beginRun()
{
    if(haveRun_)
    {
        queue_.pop_front();                 // the finished run leaves the queue
        haveRun_ = false;
    }
    if(queue_.empty())
        return false;
    Run& r = queue_.front();
    r.steps.assign(r.seq->steps.size(), Step());
    r.state = "running";
    r.start = localTime("%H:%M:%S");
    haveRun_ = true;
    phase_ = RUNNING;
    finalState_.clear();
    index_ = 0;
    stepStarted_ = false;
    stepOnce_ = pauseRequested_ = skipBreakOnce_ = false;
    // breaks_ stay: set on this run while it was shown before Start
    msg_ = "running";
    guardText_.clear();
    return true;
}

/**
 * @brief An operator control ("pause", "break Resonators/M1R1/lock" ...).
 *
 * The words allowed depend on the run's phase (allowedLocked(), also shown in
 * RUN:CMDS); anything else is refused with a reason the operator can act on.
 */
bool Runner::control(const std::string& text, const std::string& who, std::string& error)
{
    const std::string t = trim(text);
    const std::size_t sp = t.find_first_of(" \t");
    const std::string word = t.substr(0, sp);
    const std::string path = sp == std::string::npos ? std::string() : trim(t.substr(sp));
    {
        LockGuard g(*mutex_);
        if(!configured_)
        {
            error = "no run control: seqRunSetup was not in the start-up script";
            return false;
        }
        static const char* const known[] = {"start", "pause", "resume", "step", "skip", "retry", "break", "clear",
                                            "from", "stop"};
        bool isKnown = false;
        for(std::size_t i = 0; i < sizeof known / sizeof known[0]; ++i)
            isKnown = isKnown || word == known[i];
        if(!isKnown)
        {
            error = "unknown control '" + word + "' (start pause resume step skip retry break clear from stop)";
            return false;
        }
        const std::vector<std::string> allowed = allowedLocked();
        if(std::find(allowed.begin(), allowed.end(), word) == allowed.end())
        {
            const std::string state = !haveRun_ || phase_ == IDLE ? "no run"
                                      : phase_ == FINISHED ? "the run is " + finalState_
                                      : phase_ == RUNNING ? "the run is RUNNING" : "the run is PAUSED";
            if(word == "start")
                error = "start not allowed: " + (phase_ == RUNNING || phase_ == PAUSED ? state
                                                  : std::string("no run waiting in the queue"));
            else if((word == "resume" || word == "step") && phase_ == PAUSED)
                error = word + " not allowed: the step failed; retry, skip or stop";
            else if(word == "retry" && phase_ == PAUSED)
                error = "retry not allowed: the current step did not fail";
            else
                error = word + " not allowed: " + state;
            return false;
        }
        if((word == "break" || word == "clear" || word == "from") && indexOf(path) < 0)
        {
            error = word + ": '" + path + "' is not a step of " + queue_.front().id;
            return false;
        }
        Run& r = queue_.front();
        if(word == "start")
        {
            beginRun();
            logLine(queue_.front().id + " " + queue_.front().seqName + " started by " + who);
        }
        else if(word == "pause")
        {
            const StepDef::Kind k = r.seq->steps[std::min(index_, r.steps.size() - 1)].kind;
            if(stepStarted_ && (k == StepDef::WAIT || k == StepDef::CHECK || k == StepDef::DELAY))
            {
                r.steps[index_].result = "Pending";    // a wait starts again on resume
                stepStarted_ = false;
                pauseHere("paused by " + who);
            }
            else if(stepStarted_)
            {
                pauseRequested_ = true;
                msg_ = "pausing after the current step";
            }
            else
                pauseHere("paused by " + who);
        }
        else if(word == "resume" || word == "step")
        {
            phase_ = RUNNING;
            r.state = "running";
            stepOnce_ = word == "step";
            skipBreakOnce_ = true;                     // go past the breakpoint we stopped at
            msg_ = word == "step" ? "one step" : "running";
            logLine(word + " by " + who);
        }
        else if(word == "skip")
        {
            r.steps[index_].result = "Skipped";
            r.steps[index_].message = "skipped by " + who;
            logLine(r.seq->steps[index_].path + " skipped by " + who);
            ++index_;
            stepStarted_ = false;
            skipBreakOnce_ = false;
            if(index_ >= r.steps.size())
                finish("DONE", "done (last step skipped)");
        }
        else if(word == "retry")
        {
            r.steps[index_].result = "Pending";
            r.steps[index_].message.clear();
            phase_ = RUNNING;
            r.state = "running";
            skipBreakOnce_ = true;
            msg_ = "retry";
            logLine(r.seq->steps[index_].path + " retried by " + who);
        }
        else if(word == "break")
        {
            breaks_.insert(path);
            logLine("breakpoint at " + path);
        }
        else if(word == "clear")
        {
            breaks_.erase(path);
            logLine("breakpoint cleared at " + path);
        }
        else if(word == "from")
        {
            const std::size_t to = static_cast<std::size_t>(indexOf(path));
            for(std::size_t i = index_; i < to; ++i)
            {
                r.steps[i].result = "Skipped";
                r.steps[i].message = "skipped: run from " + path;
            }
            for(std::size_t i = to; i < r.steps.size() && i <= index_; ++i)
            {
                r.steps[i] = Step();
            }
            index_ = to;
            stepStarted_ = false;
            phase_ = RUNNING;
            r.state = "running";
            skipBreakOnce_ = true;
            msg_ = "running from " + path;
            logLine("run from " + path + " by " + who);
        }
        else if(word == "stop")
        {
            if(index_ < r.steps.size() && stepStarted_)
            {
                r.steps[index_].result = "Pending";
                r.steps[index_].message = "stopped";
            }
            stepStarted_ = false;
            finish("STOPPED", "stopped by " + who);
        }
    }
    publish();
    return true;
}

/** @brief Pause at the current step, with the reason. */
void Runner::pauseHere(const std::string& why)
{
    phase_ = PAUSED;
    if(haveRun_)
        queue_.front().state = "paused";
    msg_ = why;
    logLine(why);
}

/** @brief End the run with final state `state` and `why`. */
void Runner::finish(const std::string& state, const std::string& why)
{
    phase_ = FINISHED;
    finalState_ = state;
    breaks_.clear();                         // the next run starts without breakpoints
    Run& r = queue_.front();
    r.state = state == "DONE" ? "done" : state == "STOPPED" ? "stopped" : "failed";
    msg_ = why;
    guardText_.clear();
    logLine(r.id + " " + why);
}

/**
 * @brief Record the result of the current step and go to the next (or pause,
 *        skip or stop as its on_error says).
 */
void Runner::completeStep(const std::string& result, const std::string& message)
{
    Run& r = queue_.front();
    const StepDef& s = r.seq->steps[index_];
    Step& st = r.steps[index_];
    st.durationMs = nowMs() - stepStartMs_;
    st.result = result;
    st.message = message;
    if(result == "Success" && s.warnAfterMs > 0 && st.durationMs > s.warnAfterMs)
    {
        st.result = "Warning";
        st.message = "took " + seconds(st.durationMs) + " (warn after " + seconds(s.warnAfterMs) + ")";
    }
    logLine(s.path + " " + st.result + (st.message.empty() ? "" : ": " + st.message));
    stepStarted_ = false;
    guardText_.clear();
    ++index_;
    if(index_ >= r.steps.size())
    {
        finish("DONE", "done");
        return;
    }
    if(stepOnce_)
    {
        stepOnce_ = false;
        pauseHere("paused after one step");
    }
    else if(pauseRequested_)
    {
        pauseRequested_ = false;
        pauseHere("paused");
    }
}

/**
 * @brief What a failure does depends on the step's "on_error": skip (a Warning,
 *        go on), stop (Fatal, the run ends FAILED) or, by default, pause so the
 *        operator can retry, skip or stop.
 */
void Runner::stepFailed(const std::string& message)
{
    Run& r = queue_.front();
    const StepDef& s = r.seq->steps[index_];
    switch(s.onError)
    {
    case StepDef::SKIP:
        completeStep("Warning", "error, skipped (on_error skip): " + message);
        return;
    case StepDef::STOP:
        r.steps[index_].result = "Fatal";
        r.steps[index_].message = message;
        r.steps[index_].durationMs = nowMs() - stepStartMs_;
        stepStarted_ = false;
        logLine(s.path + " Fatal: " + message);
        finish("FAILED", "stopped: " + s.path + ": " + message);
        return;
    case StepDef::PAUSE:
        r.steps[index_].result = "Error";
        r.steps[index_].message = message;
        r.steps[index_].durationMs = nowMs() - stepStartMs_;
        stepStarted_ = false;
        stepOnce_ = pauseRequested_ = false;
        logLine(s.path + " Error: " + message);
        phase_ = PAUSED;
        r.state = "paused";
        msg_ = "paused at " + s.path + ": " + message + " (retry, skip or stop)";
        return;
    }
}

/**
 * @brief Evaluates a wait/check guard with the current PV values.
 *
 * False with the names in `missing` when a PV has no value: the step keeps
 * waiting (or a check fails) rather than using a stale or absent number.
 */
bool Runner::guardValue(const StepDef& s, bool& value, std::string& missing, std::string& values)
{
    double args[kMaxCalcInputs] = {0};
    std::ostringstream o;
    missing.clear();
    for(std::size_t i = 0; i < s.guard.inputs.size() && i < static_cast<std::size_t>(kMaxCalcInputs); ++i)
    {
        const PvSpec& spec = s.pvs->pvs[s.guard.inputs[i]];
        std::shared_ptr<Pv> p = pv(spec.pv);
        LockGuard g(*p->mutex);
        if(!p->connected || !p->hasValue)
        {
            missing += (missing.empty() ? "" : ", ") + spec.pv;
            continue;
        }
        args[i] = p->number;
        o << (i ? ", " : "") << spec.name << "=" << p->number;
    }
    values = o.str();
    if(!missing.empty())
        return false;
    value = s.guard.calc->evaluate(args, 0.0) != 0.0;
    return true;
}

/** @brief Start the current step (or finish when there are no more). */
void Runner::startStep()
{
    Run& r = queue_.front();
    if(index_ >= r.steps.size())
    {
        finish("DONE", "done");
        return;
    }
    const StepDef& s = r.seq->steps[index_];
    if(breaks_.count(s.path) && !skipBreakOnce_)
    {
        pauseHere("breakpoint at " + s.path);
        return;
    }
    skipBreakOnce_ = false;
    stepStarted_ = true;
    stepStartMs_ = nowMs();
    heldSinceMs_ = -1;
    r.steps[index_].result = "Running";
    r.steps[index_].message.clear();
    switch(s.kind)
    {
    case StepDef::LOG:
        completeStep("Success", s.text);
        return;
    case StepDef::COMMAND:
    {
        std::string why;
        if(!s.command.empty() && !machines_.command(s.machine, s.command, why))
        {
            stepFailed("refused: " + why);
            return;
        }
        if(s.expect.empty())
            completeStep("Success", std::string());
        return;
    }
    case StepDef::PUT:
        pv(s.pv);                        // the put goes out once connected (pollStep)
        commandSent_ = false;
        return;
    case StepDef::WAIT:
    case StepDef::CHECK:
        for(std::size_t i = 0; i < s.pvs->pvs.size(); ++i)
            pv(s.pvs->pvs[i].pv);
        return;
    case StepDef::DELAY:
        return;
    }
}

/** @brief Check the current step: its condition, timeout or delay. */
void Runner::pollStep()
{
    Run& r = queue_.front();
    const StepDef& s = r.seq->steps[index_];
    const int64_t now = nowMs();
    const int64_t elapsed = now - stepStartMs_;
    std::string text;
    switch(s.kind)
    {
    case StepDef::COMMAND:
    {
        std::string state;
        bool fault = false;
        if(!machines_.state(s.machine, state, fault))
        {
            stepFailed("machine " + s.machine + " is gone");
            return;
        }
        text = s.machine + " in " + state + ", expect " + s.expect;
        if(state == s.expect)
        {
            completeStep("Success", std::string());
            return;
        }
        if(fault)
        {
            stepFailed(s.machine + " went to " + state);
            return;
        }
        if(elapsed > s.timeoutMs)
        {
            stepFailed(s.machine + " still in " + state + " after " + seconds(s.timeoutMs) + " (expected " +
                       s.expect + ")");
            return;
        }
        break;
    }
    case StepDef::PUT:
    {
        std::shared_ptr<Pv> p = pv(s.pv);
        if(!commandSent_)
        {
            bool up;
            uint64_t token;
            {
                LockGuard g(*p->mutex);
                up = p->connected;
                token = ++p->putToken;
                p->putDone = false;
            }
            if(!up)
            {
                if(elapsed > s.timeoutMs)
                {
                    stepFailed(s.pv + " not connected after " + seconds(s.timeoutMs));
                    return;
                }
                text = s.describe() + ": waiting for " + s.pv;
                break;
            }
            std::weak_ptr<Pv> weak = p;
            const paras::client::Value v = s.isString ? paras::client::Value(s.text) : paras::client::Value(s.number);
            if(!p->channel->put(v, [weak, token](const paras::client::Status& st) {
                   if(std::shared_ptr<Pv> x = weak.lock())
                   {
                       LockGuard g(*x->mutex);
                       if(x->putToken != token)
                           return;
                       x->putDone = true;
                       x->putOk = st.ok;
                       x->putMessage = st.message;
                   }
               }))
            {
                stepFailed("put to " + s.pv + " could not be sent");
                return;
            }
            commandSent_ = true;
            text = s.describe() + " (waiting for completion)";
            break;
        }
        bool done, ok;
        std::string m;
        {
            LockGuard g(*p->mutex);
            done = p->putDone;
            ok = p->putOk;
            m = p->putMessage;
        }
        if(done)
        {
            if(ok)
                completeStep("Success", std::string());
            else
                stepFailed("put to " + s.pv + " failed: " + m);
            return;
        }
        if(elapsed > s.timeoutMs)
        {
            stepFailed("put to " + s.pv + " not completed after " + seconds(s.timeoutMs));
            return;
        }
        text = s.describe() + " (waiting for completion)";
        break;
    }
    case StepDef::WAIT:
    case StepDef::CHECK:
    {
        bool value = false;
        std::string missing, values;
        const bool have = guardValue(s, value, missing, values);
        if(!have)
        {
            text = s.describe() + ": waiting for " + missing;
            if(elapsed > s.timeoutMs)
            {
                stepFailed("not connected after " + seconds(s.timeoutMs) + ": " + missing);
                return;
            }
            break;
        }
        if(s.kind == StepDef::CHECK)
        {
            if(value)
                completeStep("Success", std::string());
            else
                stepFailed("false: " + s.describe() + " (" + values + ")");
            return;
        }
        if(value)
        {
            if(heldSinceMs_ < 0)
                heldSinceMs_ = now;
            if(now - heldSinceMs_ >= s.heldMs)
            {
                completeStep("Success", std::string());
                return;
            }
        }
        else
            heldSinceMs_ = -1;
        text = s.describe() + ": " + values + (value ? ", true" : ", false") +
               (value && s.heldMs > 0 ? " for " + seconds(now - heldSinceMs_) : std::string());
        if(elapsed > s.timeoutMs)
        {
            stepFailed("not true after " + seconds(s.timeoutMs) + ": " + values);
            return;
        }
        break;
    }
    case StepDef::DELAY:
        if(elapsed >= s.delayMs)
        {
            completeStep("Success", std::string());
            return;
        }
        text = s.describe() + ": " + seconds(elapsed);
        break;
    case StepDef::LOG:
        break;
    }
    /* RUN:GUARD: at most every 200 ms while only the time changes. */
    if(text != guardText_ && now - guardShownMs_ >= 200)
    {
        guardText_ = text;
        guardShownMs_ = now;
    }
}

/**
 * @brief Called by the engine task on every wake, after the machines.
 *
 * Quick steps (log, a command without "expect") complete within one call, up to
 * 32 in a row; a step that has to wait is polled again on the next wake.
 */
void Runner::process()
{
    {
        LockGuard g(*mutex_);
        /* Several quick steps (log, a command without expect) in one wake. */
        for(int n = 0; n < 32 && haveRun_ && phase_ == RUNNING; ++n)
        {
            const std::size_t before = index_;
            const bool wasStarted = stepStarted_;
            if(!stepStarted_)
                startStep();
            else
                pollStep();
            if(index_ == before && stepStarted_ == wasStarted)
                break;                  // waiting
            if(stepStarted_ && index_ == before)
                break;                  // started: poll from the next wake
        }
    }
    publish();
}

/** @brief The last published snapshot. */
Runner::Snapshot Runner::snapshot() const
{
    LockGuard g(*mutex_);
    return published_;
}

/**
 * @brief Build a snapshot and list the fields that changed (the mutex held).
 */
void Runner::publishLocked(std::vector<Field>& changed)
{
    const Snapshot s = buildLocked();
    diffLocked(s, changed);
}

/** @brief What the records show now (the mutex held). */
Runner::Snapshot Runner::buildLocked() const
{
    Snapshot s;
    s.state = !haveRun_ ? "IDLE" : phase_ == RUNNING ? "RUNNING" : phase_ == PAUSED ? "PAUSED"
              : phase_ == FINISHED ? finalState_ : "IDLE";
    s.cmds = allowedLocked();
    s.msg = msg_;
    s.counts.assign(5, 0.0);
    if(const Run* p = previewLocked())
    {
        // No run active: show the next one, steps Pending, so breakpoints can be set before Start.
        s.state = "IDLE";
        s.id = p->id;
        s.seq = p->seqName;
        s.msg = p->id + " " + p->seqName + " is next: Start runs it";
        for(std::size_t i = 0; i < p->seq->steps.size(); ++i)
        {
            s.paths.push_back(p->seq->steps[i].path);
            s.results.push_back("Pending");
            s.durations.push_back(std::string());
            s.messages.push_back(std::string());
        }
        s.breaks.assign(breaks_.begin(), breaks_.end());
    }
    else if(haveRun_)
    {
        const Run& r = queue_.front();
        s.id = r.id;
        s.seq = r.seqName;
        if(index_ < r.steps.size() && phase_ != FINISHED)
            s.step = r.seq->steps[index_].path;
        s.guard = phase_ == RUNNING ? guardText_ : std::string();
        for(std::size_t i = 0; i < r.steps.size(); ++i)
        {
            const Step& st = r.steps[i];
            s.paths.push_back(r.seq->steps[i].path);
            s.results.push_back(i == index_ && phase_ == PAUSED && st.result == "Pending" ? "Paused" : st.result);
            int64_t d = st.durationMs;
            if(i == index_ && stepStarted_ && phase_ == RUNNING)
                d = (nowMs() - stepStartMs_) / 500 * 500;     // live, in half seconds
            s.durations.push_back(d >= 0 ? seconds(d) : std::string());
            s.messages.push_back(st.message);
            static const char* const kinds[] = {"Success", "Skipped", "Warning", "Error", "Fatal"};
            for(int k = 0; k < 5; ++k)
                if(st.result == kinds[k])
                    s.counts[k] += 1.0;
        }
        s.breaks.assign(breaks_.begin(), breaks_.end());
    }
    s.log.assign(log_.begin(), log_.end());
    for(std::size_t i = 0; i < queue_.size(); ++i)
    {
        const Run& r = queue_[i];
        s.qId.push_back(r.id);
        s.qSeq.push_back(r.seqName);
        s.qMacros.push_back(r.macros);
        s.qWho.push_back(r.who);
        s.qStart.push_back(r.start);
        s.qState.push_back(r.state);
    }
    return s;
}

/**
 * @brief Compares the new snapshot with what was published last, so only
 *        records whose content changed are processed (no needless updates to
 *        clients).
 */
void Runner::diffLocked(const Snapshot& s, std::vector<Field>& changed)
{
    const Snapshot& p = published_;
    if(s.state != p.state) changed.push_back(STATE);
    if(s.id != p.id) changed.push_back(ID);
    if(s.seq != p.seq) changed.push_back(SEQ);
    if(s.msg != p.msg) changed.push_back(MSG);
    if(s.step != p.step) changed.push_back(STEP);
    if(s.guard != p.guard) changed.push_back(GUARD);
    if(s.cmds != p.cmds) changed.push_back(CMDS);
    if(s.breaks != p.breaks) changed.push_back(BREAK);
    if(s.paths != p.paths || s.results != p.results || s.durations != p.durations || s.messages != p.messages)
        changed.push_back(TREE);
    if(s.counts != p.counts) changed.push_back(COUNTS);
    if(s.log != p.log) changed.push_back(LOG);
    if(s.qId != p.qId || s.qSeq != p.qSeq || s.qMacros != p.qMacros || s.qWho != p.qWho || s.qStart != p.qStart ||
       s.qState != p.qState)
        changed.push_back(QUEUE);
    published_ = s;
}

/**
 * @brief Publish a new snapshot: request I/O Intr processing for the fields
 *        that changed.
 */
void Runner::publish()
{
    std::vector<Field> changed;
    {
        LockGuard g(*mutex_);
        publishLocked(changed);
    }
    for(std::size_t i = 0; i < changed.size(); ++i)
        paras::scanIoRequest(&lists_[changed[i]]);
}

std::string Runner::show() const
{
    Snapshot s;
    {
        LockGuard g(*mutex_);
        s = buildLocked();                  // now, not the last published copy (may not exist yet)
    }
    std::ostringstream o;
    o << "run control: " << s.state;
    if(!s.id.empty())
        o << "  " << s.id << " " << s.seq;
    o << "\n  message: " << s.msg << "\n  controls allowed:";
    for(std::size_t i = 0; i < s.cmds.size(); ++i)
        o << " " << s.cmds[i];
    o << (s.cmds.empty() ? " none" : "") << "\n";
    if(!s.step.empty())
        o << "  step: " << s.step << (s.guard.empty() ? "" : "\n  waiting: " + s.guard) << "\n";
    for(std::size_t i = 0; i < s.paths.size(); ++i)
    {
        const bool br = std::find(s.breaks.begin(), s.breaks.end(), s.paths[i]) != s.breaks.end();
        o << "  " << (s.paths[i] == s.step ? ">" : " ") << (br ? "*" : " ") << " " << s.paths[i] << "  "
          << s.results[i] << (s.durations[i].empty() ? "" : "  " + s.durations[i])
          << (s.messages[i].empty() ? "" : "  " + s.messages[i]) << "\n";
    }
    o << "  queue:";
    for(std::size_t i = 0; i < s.qId.size(); ++i)
        o << "\n    " << s.qId[i] << "  " << s.qSeq[i] << "  " << s.qState[i]
          << (s.qMacros[i].empty() ? "" : "  (" + s.qMacros[i] + ")");
    o << (s.qId.empty() ? " empty" : "") << "\n";
    return o.str();
}

} // namespace pseq
