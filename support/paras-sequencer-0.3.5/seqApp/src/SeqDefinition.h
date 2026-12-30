/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PSEQ_DEFINITION_H
#define PSEQ_DEFINITION_H

/*
 * A loaded state machine definition (docs/DESIGN.md, "Definition format").
 * Produced by SeqLoader from a JSON file after macro expansion and every
 * check; the engine only ever sees a definition that loaded without error.
 */

#include "CalcEngine.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace pseq {

/* Maximum PV names in one guard or computed value: the calc inputs A to L. */
const int kMaxCalcInputs = 12;

/* A PV the machine uses, by its short name in the file. */
struct PvSpec
{
    std::string name;       // short name used in guards and actions
    std::string pv;         // PV name, with an optional pva:// or ca:// prefix
    std::string field;      // field of the PV ("" = value)
    bool monitor;           // usable in guards
    unsigned queue;         // monitor queue size; 0 = the application default
    std::string doc;

    PvSpec() : monitor(false), queue(0) {}
};

/* A compiled calc expression over PV names (a guard or a computed value). */
struct Expression
{
    std::string text;                       // as written, with PV names
    std::string calcText;                   // with A..L in place of the names
    std::vector<int> inputs;                // PV index for A, B, ... in order
    std::shared_ptr<paras::CalcExpression> calc;
};

struct Action
{
    enum Kind { PUT, GET, CALL, LOG };
    Kind kind;
    int pv;                     // PUT, GET
    bool hasCalc;               // PUT: value computed from `calc`
    double number;              // PUT: constant number
    std::string text;           // PUT: constant string (isString), LOG: the line
    bool isString;
    Expression calc;            // PUT with calc
    bool wait;                  // PUT: wait for completion (default true)
    int64_t timeoutMs;          // PUT, GET, CALL; -1 = the application default
    std::string function;       // CALL
    std::vector<double> args;   // CALL
    std::string doc;

    Action() : kind(LOG), pv(-1), hasCalc(false), number(0), isString(false), wait(true), timeoutMs(-1) {}
};

struct Transition
{
    enum Trigger { GUARD, AFTER, COMMAND };
    Trigger trigger;
    Expression guard;           // GUARD
    int64_t heldMs;             // GUARD: 0 = fire at once
    int64_t afterMs;            // AFTER
    std::string command;        // COMMAND
    int to;                     // target state index
    std::string doc;

    Transition() : trigger(GUARD), heldMs(0), afterMs(0), to(-1) {}
    std::string describe() const;
};

struct State
{
    std::string name;
    std::vector<Action> entry;
    std::vector<Transition> transitions;
    int onDisconnect;           // -1 = the machine's
    int onPutFailure;           // -1 = the machine's
    std::vector<int> pvsUsed;   // PVs in the entry actions and guards (rule 10)
    std::string doc;

    State() : onDisconnect(-1), onPutFailure(-1) {}
};

struct Definition
{
    std::string machine;
    std::string status;         // prefix of the status PVs
    std::string source;         // file name, for messages
    std::string doc;
    int start;
    int onDisconnect;
    int onPutFailure;
    int onFault;                // queue overflow, loop; defaults to onPutFailure
    std::vector<PvSpec> pvs;
    std::vector<State> states;
    std::vector<std::string> commands;   // every command a transition names

    Definition() : start(-1), onDisconnect(-1), onPutFailure(-1), onFault(-1) {}
    int stateIndex(const std::string& name) const;
    int pvIndex(const std::string& name) const;
};

} // namespace pseq

#endif
