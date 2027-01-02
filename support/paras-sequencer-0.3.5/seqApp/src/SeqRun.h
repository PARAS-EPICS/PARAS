/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PSEQ_RUN_H
#define PSEQ_RUN_H

/**
 * @file SeqRun.h
 * @brief Run sequences and run control (RunManager design, phase 2; README
 *        "Runs").
 *
 * A sequence is a JSON file of steps in groups; a group may repeat its steps
 * for every value of a list ("for": "R", "in": "SB M1R1 M1R2"). Steps:
 *
 *   machine   "machine": "cav-{R}:", "command": "rfon", "expect": "SEL"
 *             send a command to a machine of this seqApp; with "expect", wait
 *             until the machine is in that state (a fault state on the way is
 *             an error). Without "command": only wait for the state. A
 *             refusal is an error.
 *   wait      "wait": "amp > 0.18", "pvs": {"amp": "$(R)LLRF:AMPER"},
 *             "held": "2 s"   until the guard is true (held that long)
 *   check     "check": "permit == 1", "pvs": {...}   true now, else an error
 *   put       "put": "TIM:RUN", "value": 1  (or "text": "...")   with completion
 *   delay     "delay": "2 s"
 *   log       "log": "text"
 * Any step: "name", "doc", "timeout" (wait 60 s, command and put 10 s, check
 * 5 s), "warn_after" (a slower success is a Warning), "on_error": "pause"
 * (default: the run pauses for the operator), "skip" (logged as a Warning, the
 * run goes on) or "stop" (Fatal: the run stops).
 *
 * The runner: one run at a time, from a queue. Controls (RUN:CTRL or the
 * shell):
 *   start  pause  resume  step  skip  retry  stop
 *   break \<path>  clear \<path>  from \<path>
 * Each is refused, with the reason, when the run's state does not allow it.
 * The runner works on the engine task; controls come from any thread.
 */

#include "SeqDefinition.h"
#include "SeqEngine.h"
#include "IoScan.h"

#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace pva { namespace osal { class IMutex; } }
namespace paras { namespace client { class Channel; class Subscription; } }

namespace pseq {

/**
 * @brief One step, after loading.
 *
 * Groups and "for" loops are flattened by the loader into a plain list; each
 * step keeps its place in the tree as a path ("Resonators/M1R1/rfon"), which
 * breakpoints and the GUI tree use.
 */
struct StepDef
{
    /** @brief What the step does. */
    enum Kind { COMMAND, WAIT, CHECK, PUT, DELAY, LOG };
    /**
     * @brief What a failed step does: pause the run, skip the step, or stop the
     *        run.
     */
    enum OnError { PAUSE, SKIP, STOP };
    Kind kind;
    std::string path;            ///< "Resonators/M1R1/rfon"
    std::string doc;
    std::string machine, command, expect;          ///< COMMAND
    std::string pv;                                ///< PUT
    bool isString;                                 ///< PUT
    double number;                                 ///< PUT
    std::string text;                              ///< PUT (string), LOG
    std::shared_ptr<Definition> pvs;               ///< WAIT, CHECK: the guard's PVs
    Expression guard;                              ///< WAIT, CHECK
    int64_t heldMs, timeoutMs, warnAfterMs, delayMs;
    OnError onError;
    /** @brief A log step. */
    StepDef() : kind(LOG), isString(false), number(0), heldMs(0), timeoutMs(0), warnAfterMs(0), delayMs(0),
                onError(PAUSE) {}
    std::string describe() const;  ///< "M1R1:LLRF:AMPER > 0.18 held 2 s" (for RUN:GUARD and seqRunShow)
};

/** @brief A loaded sequence: name, file, description and steps. */
struct SequenceDef
{
    std::string name, source, doc;
    std::vector<StepDef> steps;
};

/**
 * @brief Reads and checks a sequence.
 *
 * `machineExists` tells whether a machine of that name is loaded (command
 * steps); null accepts any.
 */
bool loadSequence(const std::string& path, const std::string& macros, SequenceDef& out, std::string& error,
                  const std::function<bool(const std::string&)>& machineExists = nullptr);

/** @brief What a run needs from the machines of the application. */
class IMachines
{
public:
    /** @brief Deleted through this interface. */
    virtual ~IMachines() {}
    /** @brief True when a machine of that name is loaded. */
    virtual bool exists(const std::string& machine) = 0;
    /**
     * @brief Send `command` to the machine.
     *
     * @return false with `error` when refused
     */
    virtual bool command(const std::string& machine, const std::string& command, std::string& error) = 0;
    /**
     * @brief Current state; `fault` when it is a fault state.
     *
     * False if unknown.
     */
    virtual bool state(const std::string& machine, std::string& state, bool& fault) = 0;
};

/**
 * @brief The run control: a queue of runs, the first of which may be running.
 *
 * Like a machine, it changes only on the engine task (process()); controls from
 * records or the shell take mutex_ and are checked at once, so a refused
 * control fails its put with the reason. What the records show is built as a
 * Snapshot and published (publish()): fields that differ from the last
 * published snapshot get a scanIoRequest().
 */
class Runner
{
public:
    /** @brief The run-control record fields (one I/O Intr list each). */
    enum Field { STATE, ID, SEQ, MSG, STEP, GUARD, CMDS, BREAK, TREE, COUNTS, LOG, QUEUE, kFields };

    /** @brief What the run-control records show. */
    struct Snapshot
    {
        std::string state, id, seq, msg, step, guard;
        std::vector<std::string> cmds, breaks, paths, results, durations, messages, log;
        std::vector<double> counts;                    ///< success, skipped, warning, error, fatal
        std::vector<std::string> qId, qSeq, qMacros, qWho, qStart, qState;
    };

    Runner(IMachines& machines, IClock& clock);
    ~Runner();

    /**
     * @brief seqRunSetup: the run IDs are "\<idName>-YYYY-MM-DD-NN"; sequence
     *        names in QUEUE:ADD are files \<dir>/\<name>.json.
     */
    void configure(const std::string& idName, const std::string& sequenceDir);
    /** @brief True after setup (seqRunSetup). */
    bool configured() const { return configured_; }

    /** @brief Thread-safe operator inputs; false with the reason. */
    bool control(const std::string& word, const std::string& who, std::string& error);
    bool add(const std::string& request, const std::string& who, std::string& error);
    bool remove(const std::string& id, std::string& error);

    /** @brief On the engine task, every wake. */
    void process();

    Snapshot snapshot() const;
    /** @brief The I/O Intr list of field `f`. */
    paras::IoScanList& list(Field f) { return lists_[f]; }
    std::string show() const;                        ///< seqRunShow

private:
    struct Pv;
    /** @brief The result of one step of a run. */
    struct Step
    {
        std::string result = "Pending", message;
        int64_t durationMs = -1;
    };
    /**
     * @brief One queued or running run: ID, sequence, macros, requester, start
     *        time, state and steps.
     */
    struct Run
    {
        std::string id, seqName, macros, who, start, state = "waiting";
        std::shared_ptr<SequenceDef> seq;
        std::vector<Step> steps;
    };
    /**
     * @brief IDLE      no run active (the next queued run is shown, steps Pending)
     * RUNNING   steps are executed one after another
     * PAUSED    stopped at a step (breakpoint, pause, or a failed step)
     * FINISHED  DONE, STOPPED or FAILED; start takes the next queued run
     */
    enum Phase { IDLE, RUNNING, PAUSED, FINISHED };

    IMachines& machines_;
    IClock& clock_;
    pva::osal::IMutex* mutex_;
    bool configured_;
    std::string idName_, dir_;
    std::deque<Run> queue_;              ///< front: the current or next run
    bool haveRun_;                       ///< queue_.front() is the current run
    Phase phase_;
    std::string finalState_;             ///< DONE, STOPPED, FAILED once finished
    std::size_t index_;                  ///< current step
    bool stepStarted_;
    bool stepOnce_, pauseRequested_, skipBreakOnce_;
    int64_t stepStartMs_, heldSinceMs_;
    bool commandSent_, putDone_, putOk_;
    std::string putMessage_;
    std::set<std::string> breaks_;
    std::map<std::string, std::shared_ptr<Pv> > pvs_;
    std::deque<std::string> log_;
    std::string msg_, guardText_;
    int64_t guardShownMs_;
    std::string lastDay_;
    int dayCounter_;
    Snapshot published_;
    paras::IoScanList lists_[kFields];

    int64_t nowMs() const;
    std::string newId();
    void logLine(const std::string& text);
    bool beginRun();
    void finish(const std::string& state, const std::string& why);
    void startStep();
    void pollStep();
    void completeStep(const std::string& result, const std::string& message);
    void stepFailed(const std::string& message);
    void pauseHere(const std::string& why);
    std::shared_ptr<Pv> pv(const std::string& name);
    bool guardValue(const StepDef& s, bool& value, std::string& missing, std::string& values);
    int indexOf(const std::string& path) const;
    Snapshot buildLocked() const;
    void diffLocked(const Snapshot& s, std::vector<Field>& changed);
    /**
     * @brief The next run, shown (steps Pending) while no run is active; null
     *        if none.
     */
    const Run* previewLocked() const;
    std::vector<std::string> allowedLocked() const;
    void publishLocked(std::vector<Field>& changed);
    void publish();
    static std::string seconds(int64_t ms);
};

} // namespace pseq

#endif
