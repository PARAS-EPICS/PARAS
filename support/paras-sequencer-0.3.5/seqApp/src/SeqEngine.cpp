/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file SeqEngine.cpp
 * @brief The state machine engine: how one Machine reacts to events.
 *
 * Read with SeqEngine.h. The rule numbers in comments and log messages ("rule
 * 9") are the behaviour rules of the design note "paras-sequencer: PVA state
 * machine for the site" (kept outside this package).
 *
 * The life of an event:
 *   1. a client task calls pvValue() (or a CMD put calls command()): the
 *      event is posted into the inbox under inboxMutex_ and the engine task
 *      is woken
 *   2. the engine task calls process(): drainInbox() moves events into
 *      queue_, then step() handles them one by one
 *   3. in RUNNING, every value or connection change re-evaluates the
 *      current state's transitions; the first one that fires enters the
 *      next state, whose entry actions then run one per step()
 */
#include "SeqEngine.h"

#include "OSALMutex.h"
#include "OSALTime.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <sstream>

using pva::osal::LockGuard;

namespace pseq {

/* ---- clock, registry, settings ------------------------------------------ */

/**
 * @brief Monotonic time: never jumps when the wall clock is set (NTP), so
 *        timers measured with it are always right.
 */
uint64_t OsalClock::nowUs()
{
    return pva::osal::monotonicMicroseconds();
}

namespace {

/**
 * @brief The BSP functions a "call" action may run, by name.
 *
 * A function-local static (registry()) is built on first use, so it exists
 * before any module registers into it, whatever the order of static
 * initialisation.
 */
struct Registry
{
    std::unique_ptr<pva::osal::IMutex> mutex;
    std::map<std::string, BspFunction> functions;
    /** @brief An empty registry with its mutex. */
    Registry() : mutex(pva::osal::createMutex()) {}
};

/** @brief The BSP function registry (made on first use). */
Registry& registry()
{
    static Registry r;
    return r;
}

/**
 * @brief A PSEQ_* setting from the environment: a whole number in [low, high].
 *
 * Anything else is reported and the default is kept, so a typo never gives a
 * machine a surprising limit.
 */
long envNumber(const char* name, long fallback, long low, long high)
{
    const char* v = std::getenv(name);
    if(!v || !*v)
        return fallback;
    char* end = 0;
    const long n = std::strtol(v, &end, 10);
    if(*end != '\0' || n < low || n > high)
    {
        std::fprintf(stderr, "paras-sequencer: %s=%s ignored (allowed %ld to %ld); using %ld\n", name, v, low, high,
                     fallback);
        return fallback;
    }
    return n;
}

} // namespace

/** @brief Register BSP function `name` (before the machines load). */
void FunctionRegistry::add(const std::string& name, const BspFunction& function)
{
    Registry& r = registry();
    LockGuard g(*r.mutex);
    r.functions[name] = function;
}

/** @brief True when BSP function `name` is registered. */
bool FunctionRegistry::exists(const std::string& name)
{
    Registry& r = registry();
    LockGuard g(*r.mutex);
    return r.functions.count(name) != 0;
}

/** @brief The BSP function `name` (empty if none). */
BspFunction FunctionRegistry::find(const std::string& name)
{
    Registry& r = registry();
    LockGuard g(*r.mutex);
    std::map<std::string, BspFunction>::const_iterator it = r.functions.find(name);
    return it == r.functions.end() ? BspFunction() : it->second;
}

/** @brief The registered BSP function names. */
std::vector<std::string> FunctionRegistry::names()
{
    Registry& r = registry();
    LockGuard g(*r.mutex);
    std::vector<std::string> out;
    for(std::map<std::string, BspFunction>::const_iterator it = r.functions.begin(); it != r.functions.end(); ++it)
        out.push_back(it->first);
    return out;
}

Settings Settings::fromEnvironment()
{
    Settings s;
    s.putTimeoutMs = envNumber("PSEQ_PUT_TIMEOUT_MS", static_cast<long>(s.putTimeoutMs), 1, 86400000L);
    s.callBudgetUs = envNumber("PSEQ_CALL_BUDGET_US", static_cast<long>(s.callBudgetUs), 1, 60000000L);
    s.connectTimeoutMs = envNumber("PSEQ_CONNECT_TIMEOUT_MS", static_cast<long>(s.connectTimeoutMs), 0, 86400000L);
    s.queueCapacity = static_cast<std::size_t>(envNumber("PSEQ_QUEUE", static_cast<long>(s.queueCapacity), 16, 1000000L));
    s.defaultMonitorQueue = static_cast<unsigned>(envNumber("PSEQ_MONITOR_QUEUE", s.defaultMonitorQueue, 1, 100000L));
    s.maxTransitionsPerSecond =
        static_cast<unsigned>(envNumber("PSEQ_MAX_TRANSITIONS", s.maxTransitionsPerSecond, 2, 1000000L));
    return s;
}

/* ---- machine ------------------------------------------------------------ */

/**
 * @brief The definition is shared and const: the machine never changes it.
 *
 * Every PV starts disconnected (disconnected_ = number of PVs) until the client
 * reports otherwise.
 */
Machine::Machine(std::shared_ptr<const Definition> def, IPvBackend& backend, IClock& clock, IStatusSink* status,
                 const Settings& settings)
    : def_(def), backend_(backend), clock_(clock), status_(status), settings_(settings),
      inboxMutex_(pva::osal::createMutex()), overflow_(false), lost_(0), values_(def->pvs.size()), phase_(IDLE),
      current_(-1), entryIndex_(0), waiting_(false), pendingToken_(0), pendingPv_(-1), pendingIsGet_(false),
      pendingDeadlineUs_(0), enteredUs_(0), connectDeadlineUs_(0), initialCheck_(false), nextToken_(0), startUs_(0),
      disconnected_(static_cast<int>(def->pvs.size())), snapMutex_(pva::osal::createMutex()), enabled_(true),
      fault_(false), transitions_(0), deadlineUs_(-1), snapValues_(def->pvs.size()), snapCurrent_(-1)
{
}

/** @brief Closes the backend. */
Machine::~Machine()
{
    backend_.close();
}

/**
 * @brief Start: open the PVs and wait (CONNECTING) for the PVs the start state
 *        uses. connectTimeoutMs bounds that wait.
 */
bool Machine::start(std::string& error)
{
    startUs_ = clock_.nowUs();
    phase_ = CONNECTING;
    connectDeadlineUs_ = startUs_ + static_cast<uint64_t>(settings_.connectTimeoutMs) * 1000u;
    {
        LockGuard g(*snapMutex_);
        snapState_ = "(connecting)";
    }
    if(status_)
    {
        status_->enabledChanged(true);
        status_->counters(0, disconnected_);
    }
    logLine("started; waiting for the PVs of state " + def_->states[def_->start].name);
    if(!backend_.open(*def_, settings_.defaultMonitorQueue, *this, error))
    {
        phase_ = IDLE;
        return false;
    }
    computeDeadline();
    return true;
}

void Machine::setWakeup(const std::function<void()>& wakeup)
{
    LockGuard g(*inboxMutex_);
    wakeup_ = wakeup;
}

/**
 * @brief The only way into the machine from other threads.
 *
 * A full inbox is not silently ignored: the overflow is remembered and
 * process() sends the machine to its on_fault state (rule 8), because a machine
 * that missed events may be acting on a wrong picture. The wakeup is called
 * outside the lock, so the woken task never waits for us.
 */
void Machine::post(const Event& e)
{
    std::function<void()> wake;
    {
        LockGuard g(*inboxMutex_);
        if(inbox_.size() >= settings_.queueCapacity)
        {
            overflow_ = true;
            ++lost_;
        }
        else
            inbox_.push_back(e);
        wake = wakeup_;
    }
    if(wake)
        wake();
}

/**
 * @brief Checked here, in the caller's thread, so a refused command fails the
 *        put at once with a reason.
 *
 * The check uses the snapshot of the current state; process() checks again when
 * it handles the command, because the state may have changed in between (rule
 * R3).
 */
bool Machine::command(const std::string& name, std::string& error)
{
    bool known = false;
    for(std::size_t i = 0; i < def_->commands.size(); ++i)
        known = known || def_->commands[i] == name;
    if(!known)
    {
        error = "machine " + def_->machine + " has no command '" + name + "'";
        return false;
    }
    {
        std::string why;
        int cur;
        bool on;
        {
            LockGuard g(*snapMutex_);
            cur = snapCurrent_;
            on = enabled_;
        }
        if(!on)
            why = name + " not allowed: " + def_->machine + " is disabled";
        else if(cur < 0)
            why = name + " not allowed: " + def_->machine + " is still connecting";
        else
        {
            bool here = false;
            const State& st = def_->states[cur];
            for(std::size_t i = 0; i < st.transitions.size(); ++i)
                here = here || (st.transitions[i].trigger == Transition::COMMAND && st.transitions[i].command == name);
            if(!here)
                why = name + " not allowed in " + st.name;
        }
        if(!why.empty())
        {
            error = why;
            logLine("command refused: " + why);
            if(status_)
                status_->message(why);
            return false;
        }
    }
    Event e;
    e.type = Event::COMMAND;
    e.text = name;
    post(e);
    return true;
}

std::vector<std::string> Machine::allowedCommands() const
{
    std::vector<std::string> out;
    LockGuard g(*snapMutex_);
    if(!enabled_ || snapCurrent_ < 0)
        return out;
    const State& st = def_->states[snapCurrent_];
    for(std::size_t i = 0; i < st.transitions.size(); ++i)
    {
        const Transition& t = st.transitions[i];
        if(t.trigger == Transition::COMMAND && std::find(out.begin(), out.end(), t.command) == out.end())
            out.push_back(t.command);
    }
    return out;
}

/** @brief Enable or disable the machine (queued for its task). */
void Machine::setEnabled(bool enabled)
{
    Event e;
    e.type = Event::ENABLE;
    e.flag = enabled;
    post(e);
}

/**
 * @brief Force the machine into `state` (operator override, logged with `who`).
 *
 * @return false with `error` for an unknown state
 */
bool Machine::overrideState(const std::string& state, const std::string& who, std::string& error)
{
    if(def_->stateIndex(state) < 0)
    {
        error = "machine " + def_->machine + " has no state '" + state + "'";
        return false;
    }
    Event e;
    e.type = Event::OVERRIDE;
    e.text = state;
    e.who = who;
    post(e);
    return true;
}

/**
 * @brief IPvSink: each callback from the client becomes an Event in the inbox.
 *
 * Nothing here touches the machine's working state.
 */
void Machine::pvConnection(int pv, bool up)
{
    Event e;
    e.type = Event::CONNECTION;
    e.pv = pv;
    e.flag = up;
    post(e);
}

void Machine::pvValue(int pv, const PvData& data)
{
    Event e;
    e.type = Event::VALUE;
    e.pv = pv;
    e.data = data;
    post(e);
}

void Machine::pvPutDone(uint64_t token, bool ok, const std::string& message)
{
    Event e;
    e.type = Event::PUT_DONE;
    e.token = token;
    e.flag = ok;
    e.text = message;
    post(e);
}

void Machine::pvGetDone(uint64_t token, bool ok, const PvData& data, const std::string& message)
{
    Event e;
    e.type = Event::GET_DONE;
    e.token = token;
    e.flag = ok;
    e.data = data;
    e.text = message;
    post(e);
}

/**
 * @brief Take everything posted so far, under the lock, into the task's own
 *        queue; the lock is then free again for other threads while we work.
 */
void Machine::drainInbox()
{
    LockGuard g(*inboxMutex_);
    while(!inbox_.empty())
    {
        queue_.push_back(inbox_.front());
        inbox_.pop_front();
    }
}

/**
 * @brief Runs until there is nothing left to do now: each step() handles one
 *        event, one entry action or one due timer.
 *
 * The loop limit is only a safety net against a bug; rule 19 (too many
 * transitions) stops real loops. computeDeadline() then tells the engine task
 * when to call again.
 */
bool Machine::process()
{
    if(phase_ == IDLE)
        return false;
    bool worked = false;
    for(unsigned guard = 0; guard < 1000000u; ++guard)
    {
        drainInbox();
        bool overflow = false;
        std::size_t lost = 0;
        {
            LockGuard g(*inboxMutex_);
            overflow = overflow_;
            lost = lost_;
            overflow_ = false;
            lost_ = 0;
        }
        if(overflow)
        {
            worked = true;
            failTo(def_->onFault, "event queue full (" + std::to_string(settings_.queueCapacity) + "): " +
                                      std::to_string(lost) + " event(s) lost (rule 8)");
            continue;
        }
        if(!step())
            break;
        worked = true;
    }
    computeDeadline();
    return worked;
}

/**
 * @brief One unit of work, chosen by phase:
 *   CONNECTING  apply connection/value events; enter the start state when
 *               its PVs are connected, or fail after connectTimeoutMs
 *   ENTERING    run the next entry action, or wait for the pending put/get;
 *               while waiting only urgent events are handled
 *   RUNNING     first check the transitions once (rule 4: a guard that is
 *               already true fires at once), then handle events and timers
 * Returns false when there is nothing to do.
 */
bool Machine::step()
{
    const uint64_t now = clock_.nowUs();
    switch(phase_)
    {
    case IDLE:
        return false;
    case CONNECTING:
        if(!queue_.empty())
        {
            Event e = queue_.front();
            queue_.pop_front();
            handleConnecting(e);
            return true;
        }
        if(startReady())
        {
            enterState(def_->start, "start", false);
            return true;
        }
        if(now >= connectDeadlineUs_)
        {
            std::string missing;
            const State& s = def_->states[def_->start];
            for(std::size_t i = 0; i < s.pvsUsed.size(); ++i)
                if(!values_[s.pvsUsed[i]].connected)
                    missing += (missing.empty() ? "" : ", ") + def_->pvs[s.pvsUsed[i]].pv;
            const int target = def_->states[def_->start].onDisconnect >= 0 ? def_->states[def_->start].onDisconnect
                                                                            : def_->onDisconnect;
            failTo(target, "not connected after " + std::to_string(settings_.connectTimeoutMs) + " ms: " + missing);
            if(phase_ == CONNECTING)   // no target state: start anyway, the guards are false until data comes
                enterState(def_->start, "start (PVs missing)", true);
            return true;
        }
        return false;
    case ENTERING:
        if(waiting_)
        {
            for(std::deque<Event>::iterator it = queue_.begin(); it != queue_.end(); ++it)
                if(isUrgent(*it))
                {
                    Event e = *it;
                    queue_.erase(it);
                    handleUrgent(e);
                    return true;
                }
            if(now >= pendingDeadlineUs_)
            {
                actionFailed(std::string(pendingIsGet_ ? "get of " : "put to ") + def_->pvs[pendingPv_].name +
                             " timed out");
                return true;
            }
            return false;
        }
        runOneAction();
        return true;
    case RUNNING:
        if(initialCheck_)
        {
            initialCheck_ = false;
            evaluate(0);
            return true;
        }
        if(!queue_.empty())
        {
            Event e = queue_.front();
            queue_.pop_front();
            handleRunning(e);
            return true;
        }
        if(timeDue(now))
        {
            evaluate(0);
            return true;
        }
        return false;
    }
    return false;
}

/**
 * @brief A disconnected PV loses its value: a guard must not act on a number
 *        from before the connection dropped (rule 9 makes such a guard false).
 */
void Machine::applyConnection(int pv, bool up)
{
    if(pv < 0 || pv >= static_cast<int>(values_.size()))
        return;
    PvData& v = values_[pv];
    if(v.connected == up)
        return;
    v.connected = up;
    if(!up)
        v.hasValue = false;
    disconnected_ += up ? -1 : 1;
    if(status_)
    {
        LockGuard g(*snapMutex_);
        status_->counters(transitions_, disconnected_);
    }
    snapshotValue(pv);
    logLine(def_->pvs[pv].pv + (up ? " connected" : " disconnected"));
}

/** @brief Copy PV `pv`'s value to the snapshot the show command reads. */
void Machine::snapshotValue(int pv)
{
    LockGuard g(*snapMutex_);
    snapValues_[pv] = values_[pv];
}

/** @brief Store a new value from a VALUE event. */
void Machine::applyValue(const Event& e)
{
    if(e.pv < 0 || e.pv >= static_cast<int>(values_.size()))
        return;
    PvData d = e.data;
    d.connected = values_[e.pv].connected || d.connected;
    d.hasValue = true;
    values_[e.pv] = d;
    snapshotValue(e.pv);
}

/**
 * @brief An event before the machine runs (waiting for its start PVs): only
 *        connections, values, enable and override are applied.
 */
void Machine::handleConnecting(const Event& e)
{
    switch(e.type)
    {
    case Event::CONNECTION:
        applyConnection(e.pv, e.flag);
        break;
    case Event::VALUE:
        applyValue(e);
        break;
    case Event::ENABLE:
        setEnabledLocal(e.flag);
        break;
    case Event::OVERRIDE:
        enterState(def_->stateIndex(e.text), "override by " + (e.who.empty() ? std::string("operator") : e.who),
                   false);
        break;
    case Event::COMMAND:
        logLine("command " + e.text + " ignored: still connecting");
        break;
    case Event::PUT_DONE:
    case Event::GET_DONE:
        break;
    }
}

/**
 * @brief While an entry action waits for its completion, the other events wait
 *        in the queue in order, except these: the completion itself, an
 *        operator override or enable, and the loss of a PV the current state
 *        uses (that must stop the state at once, rule 10).
 */
bool Machine::isUrgent(const Event& e) const
{
    switch(e.type)
    {
    case Event::PUT_DONE:
    case Event::GET_DONE:
    case Event::OVERRIDE:
    case Event::ENABLE:
        return true;
    case Event::CONNECTION:
        return !e.flag && usedByCurrent(e.pv);
    default:
        return false;
    }
}

/**
 * @brief Events handled whatever the machine does: put and get replies (a reply
 *        with an old token is ignored; its timeout already decided).
 */
void Machine::handleUrgent(const Event& e)
{
    switch(e.type)
    {
    case Event::PUT_DONE:
    case Event::GET_DONE:
        if(!waiting_ || e.token != pendingToken_)
            // Each put/get carries a token (a sequence number). A reply whose token is
            // not the pending one belongs to an operation that already timed out.
            return;   // late: its timeout already decided (put sequence numbers)
        if(!e.flag)
        {
            actionFailed(std::string(pendingIsGet_ ? "get of " : "put to ") + def_->pvs[pendingPv_].name +
                         " failed" + (e.text.empty() ? "" : ": " + e.text));
            return;
        }
        if(e.type == Event::GET_DONE)
        {
            Event v;
            v.pv = pendingPv_;
            v.data = e.data;
            v.data.connected = true;
            applyValue(v);
        }
        waiting_ = false;
        ++entryIndex_;
        return;
    case Event::OVERRIDE:
        enterState(def_->stateIndex(e.text), "override by " + (e.who.empty() ? std::string("operator") : e.who),
                   false);
        return;
    case Event::ENABLE:
        setEnabledLocal(e.flag);
        return;
    case Event::CONNECTION:
        applyConnection(e.pv, false);
        failTo(disconnectTarget(), def_->pvs[e.pv].pv + " disconnected (rule 10)");
        return;
    default:
        return;
    }
}

/**
 * @brief An event while running: a disconnect of a PV the state uses goes to
 *        the disconnect target (rule 10); values re-evaluate the guards.
 */
void Machine::handleRunning(const Event& e)
{
    switch(e.type)
    {
    case Event::CONNECTION:
        applyConnection(e.pv, e.flag);
        if(!e.flag && usedByCurrent(e.pv))
            failTo(disconnectTarget(), def_->pvs[e.pv].pv + " disconnected (rule 10)");
        else
            evaluate(0);
        return;
    case Event::VALUE:
        applyValue(e);
        evaluate(0);
        return;
    case Event::PUT_DONE:
        if(!e.flag)
            logLine("put without wait failed" + (e.text.empty() ? "" : ": " + e.text));
        return;
    case Event::GET_DONE:
        return;
    case Event::COMMAND:
        if(!enabled())
        {
            logLine("command " + e.text + " ignored: disabled");
            return;
        }
        if(!evaluate(&e.text))
            logLine("command " + e.text + " ignored in state " + def_->states[current_].name);
        return;
    case Event::ENABLE:
        setEnabledLocal(e.flag);
        if(e.flag)
            evaluate(0);
        return;
    case Event::OVERRIDE:
        enterState(def_->stateIndex(e.text), "override by " + (e.who.empty() ? std::string("operator") : e.who),
                   false);
        return;
    }
}

/** @brief True when the current state uses PV `pv`. */
bool Machine::usedByCurrent(int pv) const
{
    if(current_ < 0)
        return false;
    const State& s = def_->states[current_];
    for(std::size_t i = 0; i < s.pvsUsed.size(); ++i)
        if(s.pvsUsed[i] == pv)
            return true;
    return false;
}

/** @brief True when every PV the start state uses is connected (rule 17). */
bool Machine::startReady() const
{
    const State& s = def_->states[def_->start];
    for(std::size_t i = 0; i < s.pvsUsed.size(); ++i)
        if(!values_[s.pvsUsed[i]].connected)
            return false;
    return true;
}

/**
 * @brief Where to go on a disconnect or a failed put: the current state's own
 *        choice, else the machine's (-1: nowhere, stay and report).
 */
int Machine::disconnectTarget() const
{
    if(current_ >= 0 && def_->states[current_].onDisconnect >= 0)
        return def_->states[current_].onDisconnect;
    return def_->onDisconnect;
}

/**
 * @brief Where a failed put goes: the current state's on_put_failure, else the
 *        machine's.
 */
int Machine::putFailureTarget() const
{
    if(current_ >= 0 && def_->states[current_].onPutFailure >= 0)
        return def_->states[current_].onPutFailure;
    return def_->onPutFailure;
}

/** @brief Enable or disable the machine now (on its task) and report it. */
void Machine::setEnabledLocal(bool on)
{
    {
        LockGuard g(*snapMutex_);
        if(enabled_ == on)
            return;
        enabled_ = on;
    }
    logLine(on ? "enabled" : "disabled");
    if(status_)
        status_->enabledChanged(on);
}

/**
 * @brief Enter a state: count the transition, reset the per-state timers (held
 *        guards, the time of entry for "after"), publish the new state and
 *        start its entry actions (phase ENTERING).
 *
 * The reason ("command lock", "guard trip [trip=1]") goes to the log, so an
 * operator can see why it moved.
 */
void Machine::enterState(int index, const std::string& reason, bool fault)
{
    if(index < 0)
        return;
    const uint64_t now = clock_.nowUs();

    // rule 19: too many transitions in one second is a loop
    // recent_ holds the times of the transitions in the last second.
    recent_.push_back(now);
    while(!recent_.empty() && now - recent_.front() > 1000000u)
        recent_.pop_front();
    if(recent_.size() > settings_.maxTransitionsPerSecond)
    {
        recent_.clear();
        setEnabledLocal(false);
        const std::string why = std::to_string(settings_.maxTransitionsPerSecond + 1) +
                                " transitions within one second: a loop between states (rule 19); disabled";
        if(def_->onFault >= 0 && def_->onFault != index)
        {
            index = def_->onFault;
            fault = true;
            logLine(why);
        }
        else
        {
            logLine(why);
            fault = true;
        }
    }

    const std::string from = current_ >= 0 ? def_->states[current_].name : "(start)";
    current_ = index;
    const State& s = def_->states[index];
    phase_ = ENTERING;
    entryIndex_ = 0;
    waiting_ = false;
    initialCheck_ = false;
    enteredUs_ = now;
    heldSince_.assign(s.transitions.size(), -1);
    {
        LockGuard g(*snapMutex_);
        snapState_ = s.name;
        snapCurrent_ = index;
        fault_ = fault;
        ++transitions_;
    }
    logLine(from + " -> " + s.name + ": " + reason);
    if(status_)
    {
        status_->stateChanged(s.name, index, fault);
        LockGuard g(*snapMutex_);
        status_->counters(transitions_, disconnected_);
    }
}

/**
 * @brief Something went wrong (disconnect, failed put, full queue): go to the
 *        fault target and mark the state as entered through a fault.
 */
void Machine::failTo(int target, const std::string& reason)
{
    /* A failure in the fault state's own entry actions (its put to a PV of a
     * board that is gone), or a further failure while already in it after a
     * fault: entering it again would fail again, forever. Stay, with the
     * remaining entry actions skipped. */
    if(target >= 0 && target == current_ && (phase_ == ENTERING || fault()))
    {
        logLine(reason + "; already in " + def_->states[current_].name + (phase_ == ENTERING
                ? ", its remaining entry actions skipped" : ""));
        {
            LockGuard g(*snapMutex_);
            fault_ = true;
        }
        /* MSG keeps the fault that brought the machine here (the
         * disconnect), not this consequence of it; the log has both. */
        if(status_)
            status_->stateChanged(def_->states[current_].name, current_, true);
        if(phase_ == ENTERING)
        {
            waiting_ = false;
            phase_ = RUNNING;
            initialCheck_ = true;
        }
        return;
    }
    if(target < 0)
    {
        logLine(reason + "; no state to go to, staying");
        {
            LockGuard g(*snapMutex_);
            fault_ = true;
        }
        if(status_ && current_ >= 0)
            status_->stateChanged(def_->states[current_].name, current_, true);
        if(phase_ == ENTERING)
        {
            waiting_ = false;
            phase_ = RUNNING;
            initialCheck_ = true;
        }
        if(status_)
            status_->message(reason);
        return;
    }
    if(status_)
        status_->message(reason);
    enterState(target, reason, true);
}

/**
 * @brief The pending put or get failed: go to the put-failure target (rule 3).
 */
void Machine::actionFailed(const std::string& reason)
{
    waiting_ = false;
    failTo(putFailureTarget(), reason + " (rule 3)");
}

/**
 * @brief Runs the entry action at entryIndex_.
 *
 * A log or call action finishes at once. A put or get is started; with wait,
 * the machine stays ENTERING, waiting_ true, until the completion
 * (handleUrgent) or the deadline. When the last action is done the state is
 * RUNNING.
 */
void Machine::runOneAction()
{
    const State& s = def_->states[current_];
    if(entryIndex_ >= s.entry.size())
    {
        phase_ = RUNNING;
        initialCheck_ = true;   // rule 4
        return;
    }
    const Action& a = s.entry[entryIndex_];
    const int64_t timeoutMs = a.timeoutMs >= 0 ? a.timeoutMs : settings_.putTimeoutMs;
    switch(a.kind)
    {
    case Action::LOG:
        logLine(a.text);
        if(status_)
            status_->message(a.text);
        ++entryIndex_;
        return;
    case Action::PUT:
    {
        const uint64_t token = ++nextToken_;
        bool sent;
        if(a.isString)
            sent = backend_.putString(a.pv, a.text, a.wait, token);
        else
        {
            double value = a.number;
            if(a.hasCalc)
            {
                std::string why;
                if(!inputsValid(a.calc, &why))
                {
                    actionFailed("put to " + def_->pvs[a.pv].name + ": calc inputs not valid (" + why + ")");
                    return;
                }
                value = evalExpression(a.calc);
            }
            sent = backend_.put(a.pv, value, a.wait, token);
        }
        if(!sent)
        {
            actionFailed("put to " + def_->pvs[a.pv].name + " could not be sent");
            return;
        }
        if(!a.wait)
        {
            ++entryIndex_;
            return;
        }
        waiting_ = true;
        pendingToken_ = token;
        pendingPv_ = a.pv;
        pendingIsGet_ = false;
        pendingDeadlineUs_ = clock_.nowUs() + static_cast<uint64_t>(timeoutMs) * 1000u;
        return;
    }
    case Action::GET:
    {
        const uint64_t token = ++nextToken_;
        if(!backend_.get(a.pv, token))
        {
            actionFailed("get of " + def_->pvs[a.pv].name + " could not be sent");
            return;
        }
        waiting_ = true;
        pendingToken_ = token;
        pendingPv_ = a.pv;
        pendingIsGet_ = true;
        pendingDeadlineUs_ = clock_.nowUs() + static_cast<uint64_t>(timeoutMs) * 1000u;
        return;
    }
    case Action::CALL:
    {
        BspFunction f = FunctionRegistry::find(a.function);
        if(!f)
        {
            actionFailed("call of " + a.function + ": not registered");
            return;
        }
        // A BSP function runs on the engine task, which all machines share, so it
        // must be short. Its time is measured; going over the budget is a failure
        // that the operator sees, rather than a silent slowdown of every machine.
        const int64_t budgetUs = a.timeoutMs >= 0 ? a.timeoutMs * 1000 : settings_.callBudgetUs;
        const uint64_t t0 = clock_.nowUs();
        const int rc = f(a.args);
        const uint64_t took = clock_.nowUs() - t0;
        if(rc != 0)
        {
            actionFailed("call of " + a.function + " returned " + std::to_string(rc));
            return;
        }
        if(static_cast<int64_t>(took) > budgetUs)
        {
            actionFailed("call of " + a.function + " took " + std::to_string(took) + " us, over its budget of " +
                         std::to_string(budgetUs) + " us");
            return;
        }
        ++entryIndex_;
        return;
    }
    }
}

/**
 * @brief Rule 9: an expression is only evaluated when every input is connected,
 *        has a value and is not INVALID.
 *
 * Otherwise a guard is false and a computed put fails: the machine never acts
 * on data it cannot trust.
 */
bool Machine::validIn(const std::vector<PvData>& values, const Expression& e, std::string* why) const
{
    for(std::size_t i = 0; i < e.inputs.size(); ++i)
    {
        const PvData& v = values[e.inputs[i]];
        const char* problem = !v.connected ? "disconnected" : !v.hasValue ? "no value yet" : v.severity >= 3 ? "INVALID"
                                                                                                             : 0;
        if(problem)
        {
            if(why)
                *why = def_->pvs[e.inputs[i]].name + " " + problem;
            return false;
        }
    }
    return true;
}

/** @brief The inputs, in A..L order, then the EPICS calc engine. */
double Machine::evalIn(const std::vector<PvData>& values, const Expression& e)
{
    double args[kMaxCalcInputs] = {0};
    for(std::size_t i = 0; i < e.inputs.size() && i < static_cast<std::size_t>(kMaxCalcInputs); ++i)
        args[i] = values[e.inputs[i]].number;
    return e.calc->evaluate(args, 0.0);
}

/** @brief The inputs of `e` as name=value text, for logs. */
std::string Machine::valuesIn(const std::vector<PvData>& values, const Expression& e) const
{
    std::ostringstream out;
    for(std::size_t i = 0; i < e.inputs.size(); ++i)
    {
        const PvData& v = values[e.inputs[i]];
        out << (i ? ", " : "") << def_->pvs[e.inputs[i]].name << "=";
        if(!v.connected)
            out << "(disconnected)";
        else if(!v.hasValue)
            out << "(no value)";
        else
        {
            out << v.number;
            if(v.severity)
                out << (v.severity == 1 ? " MINOR" : v.severity == 2 ? " MAJOR" : " INVALID");
        }
    }
    return out.str();
}

/**
 * @brief Checks the current state's transitions in file order and takes the
 *        first that fires.
 *
 * `command` is the operator command being handled, or null. A guard with "held"
 * must stay true for heldMs: heldSince_ remembers when it became true and is
 * reset whenever it is false.
 */
bool Machine::evaluate(const std::string* command)
{
    if(phase_ != RUNNING || current_ < 0 || !enabled())
        return false;
    const uint64_t now = clock_.nowUs();
    const State& s = def_->states[current_];
    for(std::size_t i = 0; i < s.transitions.size(); ++i)
    {
        const Transition& t = s.transitions[i];
        bool fire = false;
        switch(t.trigger)
        {
        case Transition::GUARD:
        {
            bool ok = inputsValid(t.guard, 0);   // rule 9: bad data is false
            if(ok)
            {
                const double r = evalExpression(t.guard);
                // As in EPICS calc: any non-zero result is true; NaN (e.g. 0/0) is false.
                ok = r != 0.0 && !std::isnan(r);
            }
            if(!ok)
            {
                heldSince_[i] = -1;
                break;
            }
            if(t.heldMs <= 0)
                fire = true;
            else
            {
                if(heldSince_[i] < 0)
                    heldSince_[i] = static_cast<int64_t>(now);
                fire = now - static_cast<uint64_t>(heldSince_[i]) >= static_cast<uint64_t>(t.heldMs) * 1000u;
            }
            break;
        }
        case Transition::AFTER:
            fire = now - enteredUs_ >= static_cast<uint64_t>(t.afterMs) * 1000u;
            break;
        case Transition::COMMAND:
            fire = command != 0 && *command == t.command;
            break;
        }
        if(fire)
        {
            std::string reason = t.describe();
            if(t.trigger == Transition::GUARD)
                reason += " [" + valuesOf(t.guard) + "]";
            enterState(t.to, reason, false);
            return true;
        }
    }
    return false;
}

/**
 * @brief True when a timer of the current state is due: an "after" delay or a
 *        held guard.
 */
bool Machine::timeDue(uint64_t now) const
{
    if(current_ < 0 || !enabled())
        return false;
    const State& s = def_->states[current_];
    for(std::size_t i = 0; i < s.transitions.size(); ++i)
    {
        const Transition& t = s.transitions[i];
        if(t.trigger == Transition::AFTER && now - enteredUs_ >= static_cast<uint64_t>(t.afterMs) * 1000u)
            return true;
        if(t.trigger == Transition::GUARD && t.heldMs > 0 && heldSince_[i] >= 0 &&
           now - static_cast<uint64_t>(heldSince_[i]) >= static_cast<uint64_t>(t.heldMs) * 1000u)
            return true;
    }
    return false;
}

/**
 * @brief The earliest time something will be due without an event (a connect or
 *        put timeout, an "after", a held guard).
 *
 * The service uses it to know when the machine needs the tick.
 */
void Machine::computeDeadline()
{
    int64_t best = -1;
    const auto consider = [&best](uint64_t t) {
        if(best < 0 || static_cast<int64_t>(t) < best)
            best = static_cast<int64_t>(t);
    };
    if(phase_ == CONNECTING)
        consider(connectDeadlineUs_);
    else if(phase_ == ENTERING && waiting_)
        consider(pendingDeadlineUs_);
    else if(phase_ == RUNNING && current_ >= 0 && enabled())
    {
        const State& s = def_->states[current_];
        for(std::size_t i = 0; i < s.transitions.size(); ++i)
        {
            const Transition& t = s.transitions[i];
            if(t.trigger == Transition::AFTER)
                consider(enteredUs_ + static_cast<uint64_t>(t.afterMs) * 1000u);
            else if(t.trigger == Transition::GUARD && t.heldMs > 0 && heldSince_[i] >= 0)
                consider(static_cast<uint64_t>(heldSince_[i]) + static_cast<uint64_t>(t.heldMs) * 1000u);
        }
    }
    LockGuard g(*snapMutex_);
    deadlineUs_ = best;
}

int64_t Machine::nextDeadlineUs() const
{
    LockGuard g(*snapMutex_);
    return deadlineUs_;
}

/**
 * @brief A ring of the last logLines lines, each stamped with seconds since
 *        start; seqShow prints the tail.
 */
void Machine::logLine(const std::string& line)
{
    const uint64_t t = clock_.nowUs() - startUs_;
    char stamp[32];
    std::snprintf(stamp, sizeof stamp, "%9.3f ", static_cast<double>(t) / 1e6);
    LockGuard g(*snapMutex_);
    log_.push_back(stamp + line);
    while(log_.size() > settings_.logLines)
        log_.pop_front();
}

/**
 * @brief The current state's name.
 *
 * Read under the snapshot mutex: safe from any task.
 */
std::string Machine::stateName() const
{
    LockGuard g(*snapMutex_);
    return snapState_;
}

/**
 * @brief True when the machine is enabled.
 *
 * Read under the snapshot mutex: safe from any task.
 */
bool Machine::enabled() const
{
    LockGuard g(*snapMutex_);
    return enabled_;
}

/**
 * @brief True when the machine is in a fault state.
 *
 * Read under the snapshot mutex: safe from any task.
 */
bool Machine::fault() const
{
    LockGuard g(*snapMutex_);
    return fault_;
}

/**
 * @brief Transitions so far.
 *
 * Read under the snapshot mutex: safe from any task.
 */
uint64_t Machine::transitions() const
{
    LockGuard g(*snapMutex_);
    return transitions_;
}

/**
 * @brief The last `n` log lines.
 *
 * Read under the snapshot mutex: safe from any task.
 */
std::vector<std::string> Machine::logTail(std::size_t n) const
{
    LockGuard g(*snapMutex_);
    std::vector<std::string> out;
    const std::size_t from = log_.size() > n ? log_.size() - n : 0;
    for(std::size_t i = from; i < log_.size(); ++i)
        out.push_back(log_[i]);
    return out;
}

/**
 * @brief seqShow MACHINE: everything an operator needs to see why a machine
 *        does (or does not) move: PV values and alarms, and each transition's
 *        guard evaluated with the current values.
 */
std::string Machine::show() const
{
    std::vector<PvData> values;
    int cur;
    {
        LockGuard g(*snapMutex_);
        values = snapValues_;
        cur = snapCurrent_;
    }
    std::ostringstream out;
    out << "machine " << def_->machine << " (" << def_->source << "), status " << def_->status << "\n";
    out << "  state " << stateName() << (fault() ? " [FAULT]" : "") << (enabled() ? "" : " [DISABLED]") << ", "
        << transitions() << " transition(s)\n";
    out << "  PVs:\n";
    for(std::size_t i = 0; i < def_->pvs.size(); ++i)
    {
        const PvData& v = values[i];
        out << "    " << def_->pvs[i].name << "  " << def_->pvs[i].pv
            << (def_->pvs[i].field.empty() ? "" : "." + def_->pvs[i].field) << "  "
            << (v.connected ? (v.hasValue ? "" : "connected, no value") : "DISCONNECTED");
        if(v.connected && v.hasValue)
            out << v.number << (v.severity == 3 ? " INVALID" : v.severity == 2 ? " MAJOR" : v.severity == 1 ? " MINOR" : "");
        out << "\n";
    }
    if(cur >= 0)
    {
        const State& s = def_->states[cur];
        out << "  transitions of " << s.name << ":\n";
        for(std::size_t i = 0; i < s.transitions.size(); ++i)
        {
            const Transition& t = s.transitions[i];
            out << "    " << (i + 1) << ". " << t.describe() << " -> " << def_->states[t.to].name;
            if(t.trigger == Transition::GUARD)
            {
                std::string why;
                if(!validIn(values, t.guard, &why))
                    out << "   now false (" << why << ")";
                else
                    out << "   now " << (evalIn(values, t.guard) != 0.0 ? "true" : "false") << " ["
                        << valuesIn(values, t.guard) << "]";
            }
            if(!t.doc.empty())
                out << "   # " << t.doc;
            out << "\n";
        }
    }
    const std::vector<std::string> tail = logTail(20);
    out << "  last log lines:\n";
    for(std::size_t i = 0; i < tail.size(); ++i)
        out << "    " << tail[i] << "\n";
    return out.str();
}

} // namespace pseq
