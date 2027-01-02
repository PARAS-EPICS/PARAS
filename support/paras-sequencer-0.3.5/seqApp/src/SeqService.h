/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PSEQ_SERVICE_H
#define PSEQ_SERVICE_H

/**
 * @file SeqService.h
 * @brief The sequencer service of seqApp: the machines loaded by seqLoad, the
 *        one engine task that runs them all, and what each publishes for its
 *        status records (DevSeq.h).
 *
 * Life of a machine:
 *   seqLoad (st.cmd, before iocInit)  the definition is read and checked; the
 *                                     machine and its status records are made
 *   iocInit                           records initialized; then (device support
 *                                     init(1)) every machine starts: its PVs
 *                                     are searched, and it enters its start
 *                                     state once they connect
 *   running                           the engine task handles each machine's
 *                                     events in order; the status records follow
 *
 * The engine task waits on one event, signalled by every machine's inbox and
 * by a tick (PSEQ_TICK_MS, default 10 ms on Linux) that drives `after` and
 * `held` timers. Commands from CMD records and the shell reach a machine
 * through its thread-safe inbox.
 */

#include "SeqClientBackend.h"
#include "SeqEngine.h"
#include "SeqRun.h"
#include "IoScan.h"

#include <memory>
#include <string>
#include <vector>

namespace pva { namespace osal { class IMutex; class IEvent; class ITask; class ITimerEvent; } }

namespace pseq {

/* What a machine publishes (IStatusSink), for its records. Thread-safe. */
/**
 * @brief The bridge from a machine to its status records.
 *
 * The machine reports on the engine task; records read on the IOC's scan tasks.
 * MachineStatus keeps the latest values (Snapshot) under a mutex and, on every
 * change, calls scanIoRequest() on that field's scan list so the record
 * processes.
 */
class MachineStatus : public IStatusSink
{
public:
    /**
     * @brief The status record fields of a machine (one I/O Intr list each).
     */
    enum Field { STATE, CMDS, MSG, SINCE, ENABLE, TRANS, DISC, kFields };

    /** @brief What the status records of a machine show. */
    struct Snapshot
    {
        std::string state;
        bool fault;
        bool enabled;
        std::vector<std::string> commands;
        std::string message;
        std::string since;            ///< local time of the last state change
        uint64_t transitions;
        int disconnected;
        /** @brief Not started. */
        Snapshot() : state("(not started)"), fault(false), enabled(true), transitions(0), disconnected(0) {}
    };

    explicit MachineStatus(const std::string& machine);
    ~MachineStatus();
    /** @brief The machine this status belongs to. */
    void attach(Machine* machine) { machine_ = machine; }
    /**
     * @brief The states the definition names as fault targets (on_disconnect,
     *        on_put_failure, on_fault, machine- or state-wide).
     */
    void setFaultStates(const Definition& def);
    bool isFaultState(const std::string& state) const;
    /** @brief The machine started: "(connecting)" until its start state. */
    void connecting();

    Snapshot snapshot() const;
    /** @brief The I/O Intr list of field `f`. */
    paras::IoScanList& list(Field f) { return lists_[f]; }

    void stateChanged(const std::string& name, int index, bool fault) override;
    void message(const std::string& line) override;
    void counters(uint64_t transitions, int disconnected) override;
    void enabledChanged(bool enabled) override;

private:
    pva::osal::IMutex* mutex_;
    Machine* machine_;
    Snapshot snap_;
    std::vector<std::string> faultStates_;
    paras::IoScanList lists_[kFields];
    void refreshCommands();
};

/**
 * @brief Everything the service keeps for one loaded machine. unique_ptr: the
 *        entry owns these objects and frees them with it.
 */
struct MachineEntry
{
    std::shared_ptr<Definition> def;
    std::string type;                         ///< "json seq/cav.json"
    std::string macros;
    std::unique_ptr<ClientBackend> backend;
    std::unique_ptr<MachineStatus> status;
    std::unique_ptr<Machine> machine;
    bool started;
    /** @brief Not started. */
    MachineEntry() : started(false) {}
};

/**
 * @brief The sequencer inside seqApp.
 *
 * It is a singleton (instance()): shell commands, device supports and the run
 * control all find it the same way. IMachines is the small interface the run
 * control uses to command machines.
 */
class Service : public IMachines
{
public:
    static Service& instance();

    /**
     * @brief seqLoad: read and check `path` with `macros`; make the machine.
     *
     * On success `records` and `recordMacros` are the status database to load
     * (Ioc::loadDatabaseText).
     */
    bool load(const std::string& path, const std::string& macros, std::string& records, std::string& recordMacros,
              std::string& error);

    /**
     * @brief After iocInit: start the engine task and every machine.
     *
     * Once.
     */
    bool startAll(std::string& error);
    /** @brief True after iocInit started the machines. */
    bool started() const { return started_; }

    MachineEntry* find(const std::string& machine);
    std::vector<MachineEntry*> machines();

    /** @brief Shell reports. */
    std::string list() const;
    std::string show(const std::string& machine, std::string& error);

    /** @brief The settings in force. */
    Settings settings() const { return settings_; }

    /**
     * @brief Run control (SeqRun.h): seqRunSetup configures it and loads its
     *        records.
     */
    Runner& runner() { return runner_; }
    bool setupRuns(const std::string& idName, const std::string& sequenceDir, std::string& records,
                   std::string& error);

    /** @brief IMachines, for the runs. */
    bool exists(const std::string& machine) override;
    bool command(const std::string& machine, const std::string& command, std::string& error) override;
    bool state(const std::string& machine, std::string& state, bool& fault) override;

private:
    Service();
    pva::osal::IMutex* mutex_;
    std::vector<std::unique_ptr<MachineEntry> > entries_;
    Settings settings_;
    OsalClock clock_;
    Runner runner_;
    bool started_;
    bool stop_;
    pva::osal::IEvent* wake_;
    pva::osal::ITask* engine_;
    pva::osal::ITask* ticker_;
    pva::osal::ITimerEvent* tick_;
    unsigned tickMs_;

    void engineLoop();
    void tickLoop();
};

/**
 * @brief The status records of one machine (macros S = status prefix, M =
 *        machine).
 */
const char* machineRecords();
/** @brief The run control records (macro P = $(SEQ)). */
const char* runRecords();

} // namespace pseq

#endif
