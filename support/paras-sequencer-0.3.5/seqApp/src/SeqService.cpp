// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file SeqService.cpp
 * @brief SeqService.cpp: the machines of seqApp and their engine task
 *        (SeqService.h).
 */
#include "SeqService.h"

#include "SeqLoader.h"
#include "OSALEvent.h"
#include "OSALMutex.h"
#include "OSALTask.h"
#include "OSALTime.h"
#include "OSALTimerEvent.h"

#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <sstream>

namespace pseq {

using pva::osal::LockGuard;

/* ---- status --------------------------------------------------------------- */

/**
 * @brief The SINCE record shows when the state last changed, in local time with
 *        milliseconds, as an operator reads a clock.
 */
static std::string localTimeNow()
{
    pva::osal::TimeStamp t;
    if(!pva::osal::getCurrentTime(t))
        return std::string();
    const std::time_t s = static_cast<std::time_t>(t.secondsPastEpoch);
    std::tm tm;
    localtime_r(&s, &tm);
    char text[64];
    std::snprintf(text, sizeof text, "%04d-%02d-%02d %02d:%02d:%02d.%03d", tm.tm_year + 1900, tm.tm_mon + 1,
                  tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, static_cast<int>(t.nanoseconds / 1000000));
    return text;
}

/** @brief The status of one machine (the name is in the definition). */
MachineStatus::MachineStatus(const std::string& machine) : mutex_(pva::osal::createMutex()), machine_(0)
{
    (void)machine;
}

/** @brief Frees the mutex. */
MachineStatus::~MachineStatus()
{
    delete mutex_;
}

/**
 * @brief Returns a copy, taken under the lock: the caller then reads it at
 *        leisure while the machine may already be changing the original.
 */
MachineStatus::Snapshot MachineStatus::snapshot() const
{
    LockGuard g(*mutex_);
    return snap_;
}

/**
 * @brief A state is a "fault state" if the file sends the machine there when
 *        something goes wrong (on_disconnect, on_put_failure, on_fault).
 *
 * STATE shows a MAJOR alarm while the machine is in one.
 */
void MachineStatus::setFaultStates(const Definition& def)
{
    std::vector<int> targets;
    targets.push_back(def.onDisconnect);
    targets.push_back(def.onPutFailure);
    targets.push_back(def.onFault);
    for(std::size_t i = 0; i < def.states.size(); ++i)
    {
        targets.push_back(def.states[i].onDisconnect);
        targets.push_back(def.states[i].onPutFailure);
    }
    LockGuard g(*mutex_);
    faultStates_.clear();
    for(std::size_t i = 0; i < targets.size(); ++i)
        if(targets[i] >= 0 && targets[i] < static_cast<int>(def.states.size()))
            faultStates_.push_back(def.states[targets[i]].name);
}

/** @brief True when `state` is one of the machine's fault states. */
bool MachineStatus::isFaultState(const std::string& state) const
{
    LockGuard g(*mutex_);
    for(std::size_t i = 0; i < faultStates_.size(); ++i)
        if(faultStates_[i] == state)
            return true;
    return false;
}

void MachineStatus::connecting()
{
    {
        LockGuard g(*mutex_);
        if(snap_.state != "(not started)")
            return;
        snap_.state = "(connecting)";
    }
    paras::scanIoRequest(&lists_[STATE]);
}

/** @brief Recompute the allowed commands and publish them if they changed. */
void MachineStatus::refreshCommands()
{
    /* Called without our lock: allowedCommands() takes the machine's. */
    const std::vector<std::string> commands = machine_ ? machine_->allowedCommands() : std::vector<std::string>();
    bool changed;
    {
        LockGuard g(*mutex_);
        changed = commands != snap_.commands;
        snap_.commands = commands;
    }
    if(changed)
        paras::scanIoRequest(&lists_[CMDS]);
}

/**
 * @brief The pattern of every IStatusSink function below: change the snapshot
 *        under the lock, release it, then scanIoRequest() the lists of the
 *        fields that changed.
 *
 * The records process later on the I/O scan task and read the new snapshot.
 * Never call scanIoRequest() while holding the lock the records' read() needs.
 */
void MachineStatus::stateChanged(const std::string& name, int index, bool fault)
{
    (void)index;
    {
        LockGuard g(*mutex_);
        snap_.state = name;
        snap_.fault = fault;
        snap_.since = localTimeNow();
    }
    paras::scanIoRequest(&lists_[STATE]);
    paras::scanIoRequest(&lists_[SINCE]);
    refreshCommands();
}

void MachineStatus::message(const std::string& line)
{
    {
        LockGuard g(*mutex_);
        snap_.message = line;
    }
    paras::scanIoRequest(&lists_[MSG]);
}

void MachineStatus::counters(uint64_t transitions, int disconnected)
{
    bool t, d;
    {
        LockGuard g(*mutex_);
        t = snap_.transitions != transitions;
        d = snap_.disconnected != disconnected;
        snap_.transitions = transitions;
        snap_.disconnected = disconnected;
    }
    if(t)
        paras::scanIoRequest(&lists_[TRANS]);
    if(d)
        paras::scanIoRequest(&lists_[DISC]);
}

void MachineStatus::enabledChanged(bool enabled)
{
    {
        LockGuard g(*mutex_);
        snap_.enabled = enabled;
    }
    paras::scanIoRequest(&lists_[ENABLE]);
    paras::scanIoRequest(&lists_[STATE]);    // the STATE alarm shows DISABLE
    refreshCommands();
}

/* ---- records -------------------------------------------------------------- */

/**
 * @brief The status records, as .db text. seqLoad loads them with the macros S
 *        (status prefix) and M (machine name), as if a .db file had been given
 *        to dbLoadRecords.
 *
 * Every input record is SCAN "I/O Intr": it processes only when the machine
 * reports a change.
 */
const char* machineRecords()
{
    return
        "record(stringin, \"$(S)STATE\") {\n"
        "    field(DESC, \"current state\")\n"
        "    field(DTYP, \"pseq\")\n"
        "    field(INP,  \"@$(M) STATE\")\n"
        "    field(SCAN, \"I/O Intr\")\n"
        "}\n"
        "record(stringout, \"$(S)CMD\") {\n"
        "    field(DESC, \"command to the machine\")\n"
        "    field(DTYP, \"pseq\")\n"
        "    field(OUT,  \"@$(M) CMD\")\n"
        "}\n"
        "record(waveform, \"$(S)CMDS\") {\n"
        "    field(DESC, \"commands allowed now\")\n"
        "    field(DTYP, \"pseq\")\n"
        "    field(INP,  \"@$(M) CMDS\")\n"
        "    field(SCAN, \"I/O Intr\")\n"
        "    field(FTVL, \"STRING\")\n"
        "    field(NELM, \"32\")\n"
        "}\n"
        "record(stringin, \"$(S)MSG\") {\n"
        "    field(DESC, \"last message\")\n"
        "    field(DTYP, \"pseq\")\n"
        "    field(INP,  \"@$(M) MSG\")\n"
        "    field(SCAN, \"I/O Intr\")\n"
        "}\n"
        "record(stringin, \"$(S)SINCE\") {\n"
        "    field(DESC, \"time of the last state change\")\n"
        "    field(DTYP, \"pseq\")\n"
        "    field(INP,  \"@$(M) SINCE\")\n"
        "    field(SCAN, \"I/O Intr\")\n"
        "}\n"
        "record(stringin, \"$(S)TYPE\") {\n"
        "    field(DESC, \"machine type and source\")\n"
        "    field(DTYP, \"pseq\")\n"
        "    field(INP,  \"@$(M) TYPE\")\n"
        "    field(PINI, \"YES\")\n"
        "}\n"
        "record(bo, \"$(S)ENABLE\") {\n"
        "    field(DESC, \"machine enabled\")\n"
        "    field(DTYP, \"pseq\")\n"
        "    field(OUT,  \"@$(M) ENABLE\")\n"
        "    field(SCAN, \"I/O Intr\")\n"
        "    field(ZNAM, \"Disabled\")\n"
        "    field(ONAM, \"Enabled\")\n"
        "}\n"
        "record(longin, \"$(S)TRANS\") {\n"
        "    field(DESC, \"transitions since start\")\n"
        "    field(DTYP, \"pseq\")\n"
        "    field(INP,  \"@$(M) TRANS\")\n"
        "    field(SCAN, \"I/O Intr\")\n"
        "}\n"
        "record(longin, \"$(S)DISC\") {\n"
        "    field(DESC, \"PVs not connected\")\n"
        "    field(DTYP, \"pseq\")\n"
        "    field(INP,  \"@$(M) DISC\")\n"
        "    field(SCAN, \"I/O Intr\")\n"
        "}\n";
}

/**
 * @brief The run control records (seqRunSetup), with P the prefix.
 *
 * PINI "YES" on a few: they show their value as soon as the IOC is up.
 */
const char* runRecords()
{
    return
        "record(stringin,  \"$(P)RUN:STATE\")  { field(DTYP, \"pseqRun\") field(INP, \"@STATE\") field(SCAN, \"I/O Intr\") field(PINI, \"YES\") }\n"
        "record(stringin,  \"$(P)RUN:ID\")     { field(DTYP, \"pseqRun\") field(INP, \"@ID\")    field(SCAN, \"I/O Intr\") }\n"
        "record(stringin,  \"$(P)RUN:SEQ\")    { field(DTYP, \"pseqRun\") field(INP, \"@SEQ\")   field(SCAN, \"I/O Intr\") }\n"
        "record(stringin,  \"$(P)RUN:MSG\")    { field(DTYP, \"pseqRun\") field(INP, \"@MSG\")   field(SCAN, \"I/O Intr\") }\n"
        "record(stringin,  \"$(P)RUN:STEP\")   { field(DTYP, \"pseqRun\") field(INP, \"@STEP\")  field(SCAN, \"I/O Intr\") }\n"
        "record(stringin,  \"$(P)RUN:GUARD\")  { field(DTYP, \"pseqRun\") field(INP, \"@GUARD\") field(SCAN, \"I/O Intr\") }\n"
        "record(stringout, \"$(P)RUN:CTRL\")   { field(DTYP, \"pseqRun\") field(OUT, \"@CTRL\") }\n"
        "record(stringout, \"$(P)QUEUE:ADD\")  { field(DTYP, \"pseqRun\") field(OUT, \"@ADD\") }\n"
        "record(stringout, \"$(P)QUEUE:REMOVE\") { field(DTYP, \"pseqRun\") field(OUT, \"@REMOVE\") }\n"
        "record(waveform,  \"$(P)RUN:CMDS\")   { field(DTYP, \"pseqRun\") field(INP, \"@CMDS\") field(SCAN, \"I/O Intr\") field(PINI, \"YES\") field(FTVL, \"STRING\") field(NELM, \"16\") }\n"
        "record(waveform,  \"$(P)RUN:BREAK\")  { field(DTYP, \"pseqRun\") field(INP, \"@BREAK\") field(SCAN, \"I/O Intr\") field(FTVL, \"STRING\") field(NELM, \"128\") }\n"
        "record(waveform,  \"$(P)RUN:TREE:PATH\")   { field(DTYP, \"pseqRun\") field(INP, \"@TREE:PATH\")   field(SCAN, \"I/O Intr\") field(FTVL, \"STRING\") field(NELM, \"1024\") }\n"
        "record(waveform,  \"$(P)RUN:TREE:RESULT\") { field(DTYP, \"pseqRun\") field(INP, \"@TREE:RESULT\") field(SCAN, \"I/O Intr\") field(FTVL, \"STRING\") field(NELM, \"1024\") }\n"
        "record(waveform,  \"$(P)RUN:TREE:DUR\")    { field(DTYP, \"pseqRun\") field(INP, \"@TREE:DUR\")    field(SCAN, \"I/O Intr\") field(FTVL, \"STRING\") field(NELM, \"1024\") }\n"
        "record(waveform,  \"$(P)RUN:TREE:MSG\")    { field(DTYP, \"pseqRun\") field(INP, \"@TREE:MSG\")    field(SCAN, \"I/O Intr\") field(FTVL, \"STRING\") field(NELM, \"1024\") }\n"
        "record(waveform,  \"$(P)RUN:COUNTS\") { field(DTYP, \"pseqRun\") field(INP, \"@COUNTS\") field(SCAN, \"I/O Intr\") field(PINI, \"YES\") field(FTVL, \"DOUBLE\") field(NELM, \"5\") }\n"
        "record(waveform,  \"$(P)RUN:LOG\")    { field(DTYP, \"pseqRun\") field(INP, \"@LOG\") field(SCAN, \"I/O Intr\") field(FTVL, \"STRING\") field(NELM, \"64\") }\n"
        "record(waveform,  \"$(P)QUEUE:ID\")     { field(DTYP, \"pseqRun\") field(INP, \"@QUEUE:ID\")     field(SCAN, \"I/O Intr\") field(FTVL, \"STRING\") field(NELM, \"64\") }\n"
        "record(waveform,  \"$(P)QUEUE:SEQ\")    { field(DTYP, \"pseqRun\") field(INP, \"@QUEUE:SEQ\")    field(SCAN, \"I/O Intr\") field(FTVL, \"STRING\") field(NELM, \"64\") }\n"
        "record(waveform,  \"$(P)QUEUE:MACROS\") { field(DTYP, \"pseqRun\") field(INP, \"@QUEUE:MACROS\") field(SCAN, \"I/O Intr\") field(FTVL, \"STRING\") field(NELM, \"64\") }\n"
        "record(waveform,  \"$(P)QUEUE:WHO\")    { field(DTYP, \"pseqRun\") field(INP, \"@QUEUE:WHO\")    field(SCAN, \"I/O Intr\") field(FTVL, \"STRING\") field(NELM, \"64\") }\n"
        "record(waveform,  \"$(P)QUEUE:START\")  { field(DTYP, \"pseqRun\") field(INP, \"@QUEUE:START\")  field(SCAN, \"I/O Intr\") field(FTVL, \"STRING\") field(NELM, \"64\") }\n"
        "record(waveform,  \"$(P)QUEUE:STATE\")  { field(DTYP, \"pseqRun\") field(INP, \"@QUEUE:STATE\")  field(SCAN, \"I/O Intr\") field(FTVL, \"STRING\") field(NELM, \"64\") }\n";
}

/* ---- service --------------------------------------------------------------- */

/**
 * @brief Created on first use and never deleted: tasks and callbacks may still
 *        use it while the program exits.
 */
Service& Service::instance()
{
    static Service* s = new Service();     // lives for the process (tasks may outlive main)
    return *s;
}

/**
 * @brief The service: settings from the environment, the runner, and the tick
 *        period (PSEQ_TICK_MS, default 10 ms).
 */
Service::Service()
    : mutex_(pva::osal::createMutex()), settings_(Settings::fromEnvironment()), runner_(*this, clock_),
      started_(false), stop_(false), wake_(0), engine_(0), ticker_(0), tick_(0), tickMs_(10)
{
    const char* v = std::getenv("PSEQ_TICK_MS");
    if(v != 0)
    {
        char* end = 0;
        const long t = std::strtol(v, &end, 10);
        if(end != v && *end == '\0' && t >= 1 && t <= 1000)
            tickMs_ = static_cast<unsigned>(t);
        else
            std::fprintf(stderr, "seqApp: PSEQ_TICK_MS=%s ignored (1 to 1000 ms); using %u\n", v, tickMs_);
    }
}

/**
 * @brief The machine name and status prefix become macro values of the status
 *        records ("S=...,M=..."); characters that mean something in a macro
 *        string would break that.
 */
static bool safeMacroValue(const std::string& v)
{
    return !v.empty() && v.find_first_of(",=\"\\$() \t\n") == std::string::npos;
}

/**
 * @brief seqLoad: read and check the file, refuse a second machine with the same
 * name or status prefix, then build the parts of a machine:
 *   ClientBackend  its PVs (network)
 *   MachineStatus  what its records show
 *   Machine        the engine, joined to both
 * The records come back as text for the caller to load.
 */
bool Service::load(const std::string& path, const std::string& macros, std::string& records,
                   std::string& recordMacros, std::string& error)
{
    if(started_)
    {
        error = "seqLoad must come before iocInit";
        return false;
    }
    std::unique_ptr<MachineEntry> e(new MachineEntry());
    e->def.reset(new Definition());
    if(!loadFile(path, macros, *e->def, error, [](const std::string& n) { return FunctionRegistry::exists(n); }))
        return false;
    const Definition& d = *e->def;
    if(!safeMacroValue(d.machine) || !safeMacroValue(d.status))
    {
        error = path + ": machine name '" + d.machine + "' and status prefix '" + d.status +
                "' must not contain spaces, quotes, commas, '=', '$' or parentheses";
        return false;
    }
    {
        LockGuard g(*mutex_);
        for(std::size_t i = 0; i < entries_.size(); ++i)
        {
            if(entries_[i]->def->machine == d.machine)
            {
                error = path + ": machine '" + d.machine + "' is already loaded (from " + entries_[i]->type.substr(5) +
                        "): give each instance its own name with the macros";
                return false;
            }
            if(entries_[i]->def->status == d.status)
            {
                error = path + ": status prefix '" + d.status + "' is already used by machine '" +
                        entries_[i]->def->machine + "'";
                return false;
            }
        }
    }
    e->type = "json " + path;
    e->macros = macros;
    e->backend.reset(new ClientBackend());
    e->status.reset(new MachineStatus(d.machine));
    e->machine.reset(new Machine(e->def, *e->backend, clock_, e->status.get(), settings_));
    e->status->attach(e->machine.get());
    e->status->setFaultStates(d);
    records = machineRecords();
    recordMacros = "S=" + d.status + ",M=" + d.machine;
    LockGuard g(*mutex_);
    entries_.push_back(std::move(e));
    return true;
}

/**
 * @brief After iocInit (DevSeq::init(1)).
 *
 * All machines share one engine task: it sleeps on one event (wake_), which any
 * machine's inbox and a periodic tick signal. A second task produces the tick,
 * which drives "after" and "held" timers. Then each machine is started: it
 * opens its PVs and waits for the start state's PVs to connect.
 */
bool Service::startAll(std::string& error)
{
    {
        LockGuard g(*mutex_);
        if(started_)
            return true;
        started_ = true;
    }
    if(entries_.empty() && !runner_.configured())
        return true;
    wake_ = pva::osal::createEvent();
    tick_ = pva::osal::createTimerEvent();
    if(wake_ == 0 || tick_ == 0)
    {
        error = "cannot create the engine's event or timer";
        return false;
    }
    for(std::size_t i = 0; i < entries_.size(); ++i)
    {
        MachineEntry& e = *entries_[i];
        pva::osal::IEvent* wake = wake_;
        e.machine->setWakeup([wake]() { wake->signal(); });
    }
    engine_ = pva::osal::createTask([this]() { engineLoop(); }, "pseq", 0);
    ticker_ = pva::osal::createTask([this]() { tickLoop(); }, "pseqTick", 0);
    if(engine_ == 0 || ticker_ == 0 || !engine_->startDetached() || !ticker_->startDetached())
    {
        error = "cannot start the engine task";
        return false;
    }
    bool ok = true;
    for(std::size_t i = 0; i < entries_.size(); ++i)
    {
        MachineEntry& e = *entries_[i];
        std::string why;
        e.status->connecting();
        if(!e.machine->start(why))
        {
            error += (error.empty() ? "" : "; ") + e.def->machine + ": " + why;
            ok = false;
            continue;
        }
        e.started = true;
    }
    wake_->signal();
    return ok;
}

/** @brief The tick task: wakes the engine every tick for the timers. */
void Service::tickLoop()
{
    if(!tick_->start(tickMs_, true))
    {
        std::fprintf(stderr, "seqApp: the %u ms tick did not start: after and held timers will not fire\n",
                     tickMs_);
        return;
    }
    while(!stop_)
    {
        tick_->wait();
        wake_->signal();
    }
}

/**
 * @brief The engine task: runs every machine and the runner on each wake-up.
 */
void Service::engineLoop()
{
    while(!stop_)
    {
        wake_->wait();
        /* Every machine: its queued events, its due timers, its entry
         * actions; one machine's work never blocks another's (puts and gets
         * complete through events). */
        for(std::size_t i = 0; i < entries_.size(); ++i)
            if(entries_[i]->started)
                entries_[i]->machine->process();
        /* The run, after the machines: a command it sent is in a machine's
         * inbox already; its effect shows from the next wake on. */
        if(runner_.configured())
            runner_.process();
    }
}

/**
 * @brief IMachines: what the run control may do with machines (exists, command,
 *        state).
 *
 * A run step "command" goes through the same check as a CMD put.
 */
bool Service::exists(const std::string& machine)
{
    return find(machine) != 0;
}

bool Service::command(const std::string& machine, const std::string& command, std::string& error)
{
    MachineEntry* e = find(machine);
    if(e == 0 || !e->started)
    {
        error = "machine " + machine + " is not running";
        return false;
    }
    return e->machine->command(command, error);
}

bool Service::state(const std::string& machine, std::string& state, bool& fault)
{
    MachineEntry* e = find(machine);
    if(e == 0)
        return false;
    const MachineStatus::Snapshot s = e->status->snapshot();
    state = s.state;
    fault = s.fault || e->status->isFaultState(s.state);
    return true;
}

/**
 * @brief Set up run control: the ID record name and the sequence directory;
 *        `records` gets the records to load.
 *
 * @return false with `error` (after iocInit, or a bad directory)
 */
bool Service::setupRuns(const std::string& idName, const std::string& sequenceDir, std::string& records,
                        std::string& error)
{
    if(started_)
    {
        error = "seqRunSetup must come before iocInit";
        return false;
    }
    if(runner_.configured())
    {
        error = "seqRunSetup is given once";
        return false;
    }
    if(idName.empty() || idName.find_first_of(" ,\"") != std::string::npos)
    {
        error = "the run ID name must be one word (e.g. LINAC)";
        return false;
    }
    runner_.configure(idName, sequenceDir);
    records = runRecords();
    return true;
}

/** @brief The machine entry `machine`, or null. */
MachineEntry* Service::find(const std::string& machine)
{
    LockGuard g(*mutex_);
    for(std::size_t i = 0; i < entries_.size(); ++i)
        if(entries_[i]->def->machine == machine)
            return entries_[i].get();
    return 0;
}

/** @brief Every machine entry. */
std::vector<MachineEntry*> Service::machines()
{
    LockGuard g(*mutex_);
    std::vector<MachineEntry*> out;
    for(std::size_t i = 0; i < entries_.size(); ++i)
        out.push_back(entries_[i].get());
    return out;
}

/** @brief Shell reports: seqShow with and without a machine name. */
std::string Service::list() const
{
    std::ostringstream o;
    LockGuard g(*mutex_);
    o << entries_.size() << " machine(s); tick " << tickMs_ << " ms; PV protocol without prefix: "
      << defaultProvider() << "\n";
    for(std::size_t i = 0; i < entries_.size(); ++i)
    {
        const MachineEntry& e = *entries_[i];
        const MachineStatus::Snapshot s = e.status->snapshot();
        o << "  " << e.def->machine << "  " << s.state << (s.fault ? " [FAULT]" : "")
          << (s.enabled ? "" : " [DISABLED]") << "  transitions " << s.transitions << "  PVs not connected "
          << s.disconnected << "  status " << e.def->status << "  (" << e.type << ")\n";
    }
    return o.str();
}

/**
 * @brief The seqShow text for one machine.
 *
 * @return "" with `error` when there is no such machine
 */
std::string Service::show(const std::string& machine, std::string& error)
{
    MachineEntry* e = find(machine);
    if(e == 0)
    {
        error = "no machine '" + machine + "' (seqShow lists them)";
        return std::string();
    }
    std::ostringstream o;
    o << e->machine->show();
    const MachineStatus::Snapshot s = e->status->snapshot();
    o << "  commands allowed now:";
    for(std::size_t i = 0; i < s.commands.size(); ++i)
        o << " " << s.commands[i];
    o << (s.commands.empty() ? " none" : "") << "\n";
    o << "  connections:\n";
    const std::vector<std::string> pvs = e->backend->describe();
    for(std::size_t i = 0; i < pvs.size(); ++i)
        o << "    " << e->def->pvs[i].name << "  " << pvs[i] << "\n";
    return o.str();
}

} // namespace pseq
