/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PSEQ_DEFINITION_H
#define PSEQ_DEFINITION_H

/**
 * @file SeqDefinition.h
 * @brief A loaded state machine definition (docs/DESIGN.md, "Definition
 *        format").
 *
 * Produced by SeqLoader from a JSON file after macro expansion and every check;
 * the engine only ever sees a definition that loaded without error.
 */

#include "CalcEngine.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

/**
 * @brief How a machine file becomes these structures (example, abridged):
 *
 *   { "machine": "cav-$(R)", "start": "OFF",
 *     "pvs":    { "run":  { "pv": "$(R)LLRF:RUN" },
 *                 "trip": { "pv": "$(R)LLRF:TRIP", "monitor": true } },
 *     "states": {
 *       "OFF": { "entry": [ { "put": "run", "value": 0 } ],
 *                "when":  [ { "command": "rfon", "to": "SEL" } ] },
 *       "SEL": { "entry": [ { "put": "run", "value": 1 } ],
 *                "when":  [ { "guard": "trip", "to": "OFF" } ] } } }
 *   (seq/cav.json is the full example)
 *
 *   Definition  the whole file: machine name, start state, PVs, states
 *   PvSpec      one entry of "pvs"
 *   State       one entry of "states": its entry actions and transitions
 *   Action      one entry action (put, get, call, log)
 *   Transition  one way out of a state: a guard, a timer or a command
 *   Expression  a guard or computed value, compiled to an EPICS calc
 *
 * States and PVs are referred to by index (into states / pvs), so the
 * engine never looks a name up while it runs.
 */
namespace pseq {

/* Maximum PV names in one guard or computed value: the calc inputs A to L. */
/**
 * @brief A guard such as "rf == 0 && vac < 1e-6" is run by the same calc engine
 *        as an EPICS calc record, which has twelve inputs named A to L.
 *
 * The loader replaces each PV name by one of those letters.
 */
const int kMaxCalcInputs = 12;

/** @brief A PV the machine uses, by its short name in the file. */
struct PvSpec
{
    std::string name;       ///< short name used in guards and actions
    std::string pv;         ///< PV name, with an optional pva:// or ca:// prefix
    std::string field;      ///< field of the PV ("" = value)
    /**
     * @brief A guard can only use PVs the machine is subscribed to (monitored):
     *        it must always have the latest value without asking for it.
     */
    bool monitor;           ///< usable in guards
    unsigned queue;         ///< monitor queue size; 0 = the application default
    std::string doc;

    /** @brief No monitor, default queue. */
    PvSpec() : monitor(false), queue(0) {}
};

/**
 * @brief A compiled calc expression over PV names (a guard or a computed
 *        value).
 */
struct Expression
{
    std::string text;                       ///< as written, with PV names
    std::string calcText;                   ///< with A..L in place of the names
    std::vector<int> inputs;                ///< PV index for A, B, ... in order
    std::shared_ptr<paras::CalcExpression> calc;
};

/**
 * @brief One entry action.
 *
 * Entry actions run in order when the state is entered; with wait, a put waits
 * for its completion (put-callback, like caput -c) before the next action
 * starts.
 */
struct Action
{
    /** @brief What the action does: put, get, call a BSP function or log. */
    enum Kind { PUT, GET, CALL, LOG };
    Kind kind;
    int pv;                     ///< PUT, GET
    bool hasCalc;               ///< PUT: value computed from `calc`
    double number;              ///< PUT: constant number
    std::string text;           ///< PUT: constant string (isString), LOG: the line
    bool isString;
    Expression calc;            ///< PUT with calc
    bool wait;                  ///< PUT: wait for completion (default true)
    int64_t timeoutMs;          ///< PUT, GET, CALL; -1 = the application default
    std::string function;       ///< CALL
    std::vector<double> args;   ///< CALL
    std::string doc;

    /** @brief A log action that waits, with the default timeout. */
    Action() : kind(LOG), pv(-1), hasCalc(false), number(0), isString(false), wait(true), timeoutMs(-1) {}
};

/**
 * @brief How a state is left:
 *   GUARD    when the expression becomes true (and stays true for heldMs)
 *   AFTER    afterMs after the state was entered
 *   COMMAND  when an operator sends the command (CMD record or shell)
 * The first transition in file order that fires wins.
 */
struct Transition
{
    /**
     * @brief What fires the transition: a guard (optionally held), a delay
     *        after entry, or an operator command.
     */
    enum Trigger { GUARD, AFTER, COMMAND };
    Trigger trigger;
    Expression guard;           ///< GUARD
    int64_t heldMs;             ///< GUARD: 0 = fire at once
    int64_t afterMs;            ///< AFTER
    std::string command;        ///< COMMAND
    int to;                     ///< target state index
    std::string doc;

    /** @brief A guard transition, not held, to no state yet. */
    Transition() : trigger(GUARD), heldMs(0), afterMs(0), to(-1) {}
    std::string describe() const;
};

/**
 * @brief onDisconnect / onPutFailure: where to go when a PV this state uses
 *        disconnects or a put fails; -1 uses the machine-wide choice.
 */
struct State
{
    std::string name;
    std::vector<Action> entry;
    std::vector<Transition> transitions;
    int onDisconnect;           ///< -1 = the machine's
    int onPutFailure;           ///< -1 = the machine's
    std::vector<int> pvsUsed;   ///< PVs in the entry actions and guards (rule 10)
    std::string doc;

    /** @brief No per-state failure targets. */
    State() : onDisconnect(-1), onPutFailure(-1) {}
};

/**
 * @brief A loaded machine: name, status prefix, PVs, states, the start state
 *        and the failure targets.
 */
struct Definition
{
    std::string machine;
    std::string status;         ///< prefix of the status PVs
    std::string source;         ///< file name, for messages
    std::string doc;
    int start;
    int onDisconnect;
    int onPutFailure;
    int onFault;                ///< queue overflow, loop; defaults to onPutFailure
    std::vector<PvSpec> pvs;
    std::vector<State> states;
    std::vector<std::string> commands;   ///< every command a transition names

    /** @brief Nothing loaded yet. */
    Definition() : start(-1), onDisconnect(-1), onPutFailure(-1), onFault(-1) {}
    int stateIndex(const std::string& name) const;
    int pvIndex(const std::string& name) const;
};

} // namespace pseq

#endif
