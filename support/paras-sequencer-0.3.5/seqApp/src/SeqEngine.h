/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PSEQ_ENGINE_H
#define PSEQ_ENGINE_H

/**
 * @file SeqEngine.h
 * @brief The state machine engine (docs/DESIGN.md, "Behaviour rules").
 *
 * One Machine runs one loaded Definition. Everything that happens to it
 * (monitor updates, connection changes, put and get completions, operator
 * commands) arrives as an event through a thread-safe inbox. Only process(),
 * called by the machine's own task, reads or changes the machine's state, so
 * every guard sees one consistent set of values.
 *
 * The engine is written on the OSAL only. It reaches PVs through IPvBackend
 * (the PARAS client in the application, a fake in the tests), reads time
 * through IClock and reports through IStatusSink.
 */

#include "SeqDefinition.h"

#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace pva { namespace osal { class IMutex; } }

namespace pseq {

/** @brief A PV's latest value as the engine sees it. */
struct PvData
{
    bool connected;
    bool hasValue;
    double number;          ///< numbers; enums by index
    std::string text;       ///< strings (and the text of any value, for logs)
    int severity;           ///< 0 NO_ALARM, 1 MINOR, 2 MAJOR, 3 INVALID

    /** @brief Disconnected, no value. */
    PvData() : connected(false), hasValue(false), number(0), severity(0) {}
};

/* Where the back end delivers what happens to the PVs (thread-safe). */
/**
 * @brief Interfaces (classes with only pure virtual functions) separate the engine
 * from the outside world:
 *   IPvSink      results come in       (implemented by Machine)
 *   IPvBackend   PV operations go out  (ClientBackend; a fake in the tests)
 *   IClock       time                  (OsalClock; a fake clock in the tests)
 *   IStatusSink  status goes out       (MachineStatus)
 * This is what lets SeqEngineTest run every rule without a network or real
 * time.
 */
class IPvSink
{
public:
    /** @brief Deleted through this interface. */
    virtual ~IPvSink() {}
    /** @brief PV `pv` connected (`up`) or disconnected. */
    virtual void pvConnection(int pv, bool up) = 0;
    /** @brief A new value (monitor update) of PV `pv`. */
    virtual void pvValue(int pv, const PvData& data) = 0;
    /**
     * @brief The put with `token` finished (`ok`, or the reason in `message`).
     */
    virtual void pvPutDone(uint64_t token, bool ok, const std::string& message) = 0;
    /**
     * @brief The get with `token` finished with `data` (or failed, `message`
     *        says why).
     */
    virtual void pvGetDone(uint64_t token, bool ok, const PvData& data, const std::string& message) = 0;
};

/**
 * @brief PV access for one machine.
 *
 * Calls come from the machine's task only.
 */
class IPvBackend
{
public:
    /** @brief Deleted through this interface. */
    virtual ~IPvBackend() {}
    /**
     * @brief Open every PV of the definition; results arrive through `sink`.
     */
    virtual bool open(const Definition& def, unsigned defaultQueue, IPvSink& sink, std::string& error) = 0;
    /**
     * @brief Start a put; false if it could not be sent.
     *
     * With wait, pvPutDone follows.
     */
    virtual bool put(int pv, double value, bool wait, uint64_t token) = 0;
    /** @brief The same for a string value. */
    virtual bool putString(int pv, const std::string& value, bool wait, uint64_t token) = 0;
    /** @brief Start a get; pvGetDone follows. */
    virtual bool get(int pv, uint64_t token) = 0;
    /** @brief Close every PV; no more results arrive. */
    virtual void close() = 0;
};

/** @brief Where the engine takes its time from. */
class IClock
{
public:
    /** @brief Deleted through this interface. */
    virtual ~IClock() {}
    virtual uint64_t nowUs() = 0;           ///< monotonic
};

/** @brief The OSAL's monotonic clock. */
class OsalClock : public IClock
{
public:
    uint64_t nowUs();
};

/**
 * @brief What the machine reports for its status records: from its task, and
 *        message() also from the thread of a refused command (thread-safe).
 */
class IStatusSink
{
public:
    /** @brief Deleted through this interface. */
    virtual ~IStatusSink() {}
    /**
     * @brief The machine entered state `name` (index `index`; `fault` for a
     *        fault state).
     */
    virtual void stateChanged(const std::string& name, int index, bool fault) = 0;
    /** @brief A log line for the status message record. */
    virtual void message(const std::string& line) = 0;
    /** @brief The transition count and the number of PVs disconnected. */
    virtual void counters(uint64_t transitions, int disconnected) = 0;
    /** @brief The machine was enabled or disabled. */
    virtual void enabledChanged(bool enabled) = 0;
};

/**
 * @brief BSP functions, registered by the application before machines load.
 */
typedef std::function<int(const std::vector<double>&)> BspFunction;

/** @brief The BSP functions machines may call by name ("call" actions). */
class FunctionRegistry
{
public:
    static void add(const std::string& name, const BspFunction& function);
    static bool exists(const std::string& name);
    static BspFunction find(const std::string& name);
    static std::vector<std::string> names();
};

/**
 * @brief Limits and defaults for all machines; each can be changed with a
 *        PSEQ_* environment variable (Settings::fromEnvironment, README
 *        "Settings"). maxTransitionsPerSecond stops a machine whose guards make
 *        it loop between states: it goes to its on_fault state instead.
 */
struct Settings
{
    int64_t putTimeoutMs;           ///< default for put and get with completion
    int64_t callBudgetUs;           ///< default BSP call budget
    int64_t connectTimeoutMs;       ///< start state's PVs must connect within this
    std::size_t queueCapacity;      ///< events waiting in a machine's inbox
    unsigned defaultMonitorQueue;   ///< PSEQ_MONITOR_QUEUE
    unsigned maxTransitionsPerSecond;
    std::size_t logLines;

    /**
     * @brief The defaults (10 s put timeout, 1 ms call budget, 5 s connect
     *        timeout, ...); fromEnvironment() applies the PSEQ_* variables.
     */
    Settings()
        : putTimeoutMs(10000), callBudgetUs(1000), connectTimeoutMs(5000), queueCapacity(1000),
          defaultMonitorQueue(10), maxTransitionsPerSecond(100), logLines(200) {}

    /**
     * @brief Settings from the PSEQ_* environment variables, over these
     *        defaults.
     */
    static Settings fromEnvironment();
};

/**
 * @brief Threading rule of the engine: any thread may post an event (the
 *        IPvSink functions, command(), setEnabled()); only process(), on the
 *        engine task, handles events and changes the state.
 *
 * The inbox (any thread) and the snapshot (read by status and shell) have their
 * own mutexes; the working state below "machine task only" needs none.
 */
class Machine : public IPvSink
{
public:
    Machine(std::shared_ptr<const Definition> def, IPvBackend& backend, IClock& clock, IStatusSink* status,
            const Settings& settings);
    ~Machine();
    Machine(const Machine&) = delete;
    Machine& operator=(const Machine&) = delete;

    /** @brief Opens the PVs and starts waiting for the start state's PVs. */
    bool start(std::string& error);

    /**
     * @brief Called whenever an event is posted (to wake the machine's task).
     */
    void setWakeup(const std::function<void()>& wakeup);

    /**
     * @brief Operator inputs (thread-safe). command(): accepted only if the
     *        current state has a transition on it and the machine is enabled
     *        and running; otherwise false, with the reason in `error` ("Lock
     *        not allowed in OFF"), logged and sent to IStatusSink::message.
     *
     * A command accepted just before the state changes is checked again against
     * the new state and logged if it no longer applies (design doc, R3).
     */
    bool command(const std::string& name, std::string& error);
    /**
     * @brief Commands the current state accepts now, in transition order (empty
     *        while connecting or disabled).
     *
     * Thread-safe.
     */
    std::vector<std::string> allowedCommands() const;
    void setEnabled(bool enabled);
    bool overrideState(const std::string& state, const std::string& who, std::string& error);

    /** @brief IPvSink (thread-safe). */
    void pvConnection(int pv, bool up);
    void pvValue(int pv, const PvData& data);
    void pvPutDone(uint64_t token, bool ok, const std::string& message);
    void pvGetDone(uint64_t token, bool ok, const PvData& data, const std::string& message);

    /**
     * @brief Runs everything that is due: queued events, timers, entry actions.
     *
     * The machine's task calls it when woken and at its deadline.
     */
    bool process();

    /**
     * @brief Monotonic time (us) of the next timer, or -1 for none
     *        (thread-safe).
     */
    int64_t nextDeadlineUs() const;

    /** @brief Inspection (thread-safe snapshots). */
    const Definition& definition() const { return *def_; }
    std::string stateName() const;
    bool enabled() const;
    bool fault() const;
    uint64_t transitions() const;
    std::vector<std::string> logTail(std::size_t n) const;
    std::string show() const;           ///< for pseqShow

private:
    /**
     * @brief IDLE        not started
     * CONNECTING  waiting for the start state's PVs to connect
     * ENTERING    running the entry actions of the current state, one by one
     * RUNNING     entry actions done; transitions are checked on each event
     */
    enum Phase { IDLE, CONNECTING, ENTERING, RUNNING };

    /**
     * @brief One event for the machine's task: a connection, value, put or get
     *        reply, command, enable or override.
     */
    struct Event
    {
        /** @brief Which event. */
        enum Type { CONNECTION, VALUE, PUT_DONE, GET_DONE, COMMAND, ENABLE, OVERRIDE };
        Type type;
        int pv;
        bool flag;              ///< CONNECTION up, PUT/GET ok, ENABLE on
        uint64_t token;
        PvData data;
        std::string text;       ///< command, override state, message
        std::string who;
        /** @brief An empty VALUE event. */
        Event() : type(VALUE), pv(-1), flag(false), token(0) {}
    };

    std::shared_ptr<const Definition> def_;
    IPvBackend& backend_;
    IClock& clock_;
    IStatusSink* status_;
    Settings settings_;

    /** @brief inbox (any thread) */
    std::unique_ptr<pva::osal::IMutex> inboxMutex_;
    std::deque<Event> inbox_;
    bool overflow_;
    std::size_t lost_;
    std::function<void()> wakeup_;

    /** @brief machine task only */
    std::deque<Event> queue_;
    std::vector<PvData> values_;
    Phase phase_;
    int current_;
    std::size_t entryIndex_;
    bool waiting_;
    uint64_t pendingToken_;
    int pendingPv_;
    bool pendingIsGet_;
    uint64_t pendingDeadlineUs_;
    uint64_t enteredUs_;
    uint64_t connectDeadlineUs_;
    bool initialCheck_;
    std::vector<int64_t> heldSince_;
    std::deque<uint64_t> recent_;
    uint64_t nextToken_;
    uint64_t startUs_;
    int disconnected_;

    /** @brief snapshot (any thread) */
    std::unique_ptr<pva::osal::IMutex> snapMutex_;
    std::string snapState_;
    bool enabled_;
    bool fault_;
    uint64_t transitions_;
    int64_t deadlineUs_;
    std::deque<std::string> log_;
    std::vector<PvData> snapValues_;
    int snapCurrent_;

    void post(const Event& e);
    void drainInbox();
    bool step();
    void handleConnecting(const Event& e);
    void handleRunning(const Event& e);
    bool isUrgent(const Event& e) const;
    void handleUrgent(const Event& e);
    void applyValue(const Event& e);
    void applyConnection(int pv, bool up);
    bool usedByCurrent(int pv) const;
    bool startReady() const;
    void enterState(int index, const std::string& reason, bool fault);
    void failTo(int target, const std::string& reason);
    void runOneAction();
    void actionFailed(const std::string& reason);
    bool evaluate(const std::string* command);
    /**
     * @brief True when every input of `e` is connected and has a value (else
     *        `why`).
     */
    bool inputsValid(const Expression& e, std::string* why) const { return validIn(values_, e, why); }
    /** @brief The value of `e` on the current inputs. */
    double evalExpression(const Expression& e) const { return evalIn(values_, e); }
    bool validIn(const std::vector<PvData>& values, const Expression& e, std::string* why) const;
    static double evalIn(const std::vector<PvData>& values, const Expression& e);
    void snapshotValue(int pv);
    bool timeDue(uint64_t now) const;
    void computeDeadline();
    void logLine(const std::string& line);
    /** @brief The inputs of `e` as text. */
    std::string valuesOf(const Expression& e) const { return valuesIn(values_, e); }
    std::string valuesIn(const std::vector<PvData>& values, const Expression& e) const;
    int disconnectTarget() const;
    int putFailureTarget() const;
    void setEnabledLocal(bool on);
};

} // namespace pseq

#endif
