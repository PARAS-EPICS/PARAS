/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file SeqLoader.cpp
 * @brief The loader: JSON text -> checked Definition, in three stages:
 *   1. macro expansion: $(R) etc. replaced, as dbLoadRecords does
 *   2. JSON parsing (paras::parseJson): text -> a tree of JsonValue
 *   3. Loader::load(): walk the tree, check every key and value, resolve
 *      state and PV names to indexes and compile every expression
 * Every error names the file and where in it ("state LOCKED, transition 1:
 * ...") so the author can fix it without reading this code.
 */
#include "SeqLoader.h"

#include "Json.h"

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

namespace pseq {

/**
 * @brief Linear searches: a machine has tens of states and PVs at most, and the
 *        names are looked up only while loading.
 */
int Definition::stateIndex(const std::string& name) const
{
    for(std::size_t i = 0; i < states.size(); ++i)
        if(states[i].name == name)
            return static_cast<int>(i);
    return -1;
}

/** @brief The index of PV `name` of the definition, or -1. */
int Definition::pvIndex(const std::string& name) const
{
    for(std::size_t i = 0; i < pvs.size(); ++i)
        if(pvs[i].name == name)
            return static_cast<int>(i);
    return -1;
}

namespace {

/** @brief Milliseconds as text: whole seconds as "N s", else "N ms". */
std::string msText(int64_t ms)
{
    if(ms % 1000 == 0)
        return std::to_string(ms / 1000) + " s";
    return std::to_string(ms) + " ms";
}

} // namespace

/**
 * @brief How a transition is shown in logs and seqShow: "trip || !locked held
 *        500 ms", "after 2 s", "command lock".
 */
std::string Transition::describe() const
{
    switch(trigger)
    {
    case GUARD:
        return heldMs > 0 ? guard.text + " held " + msText(heldMs) : guard.text;
    case AFTER:
        return "after " + msText(afterMs);
    case COMMAND:
        return "command " + command;
    }
    return "";
}

bool parseDuration(const std::string& text, int64_t& ms)
{
    const char* s = text.c_str();
    char* end = 0;
    const double v = std::strtod(s, &end);
    if(end == s || !(v >= 0) || std::isinf(v))
        return false;
    std::string unit(end);
    std::size_t a = 0;
    while(a < unit.size() && std::isspace(static_cast<unsigned char>(unit[a])))
        ++a;
    std::size_t b = unit.size();
    while(b > a && std::isspace(static_cast<unsigned char>(unit[b - 1])))
        --b;
    unit = unit.substr(a, b - a);
    double scale;
    if(unit.empty() || unit == "s" || unit == "sec")
        scale = 1000.0;
    else if(unit == "ms")
        scale = 1.0;
    else if(unit == "min")
        scale = 60000.0;
    else if(unit == "h")
        scale = 3600000.0;
    else
        return false;
    const double r = v * scale;
    if(r > 9.0e15)
        return false;
    ms = static_cast<int64_t>(std::llround(r));
    return true;
}

namespace {

/* EPICS macro expansion, as dbLoadRecords: $(NAME), ${NAME}, $(NAME=default).
 * Values may themselves hold references, expanded to a depth of 10. An
 * undefined name without a default is an error. */
/** @brief "P=LINAC:,R=M1R1:" -> { P: "LINAC:", R: "M1R1:" }. */
bool parseMacros(const std::string& list, std::map<std::string, std::string>& out, std::string& error)
{
    std::size_t i = 0;
    while(i < list.size())
    {
        std::size_t comma = list.find(',', i);
        if(comma == std::string::npos)
            comma = list.size();
        std::string item = list.substr(i, comma - i);
        i = comma + 1;
        std::size_t a = 0, b = item.size();
        while(a < b && std::isspace(static_cast<unsigned char>(item[a])))
            ++a;
        while(b > a && std::isspace(static_cast<unsigned char>(item[b - 1])))
            --b;
        item = item.substr(a, b - a);
        if(item.empty())
            continue;
        const std::size_t eq = item.find('=');
        if(eq == std::string::npos || eq == 0)
        {
            error = "macro '" + item + "' is not NAME=value";
            return false;
        }
        out[item.substr(0, eq)] = item.substr(eq + 1);
    }
    return true;
}

/**
 * @brief Expand $(NAME) macros in `text` with `values`, at most 10 deep.
 *
 * @return false with `error` for an undefined macro or a loop
 */
bool expand(const std::string& text, const std::map<std::string, std::string>& values, int depth, std::string& out,
            std::string& error)
{
    if(depth > 10)
    {
        error = "macros refer to each other more than 10 deep";
        return false;
    }
    int line = 1;
    for(std::size_t i = 0; i < text.size(); ++i)
    {
        const char c = text[i];
        if(c == '\n')
            ++line;
        if(c != '$' || i + 1 >= text.size() || (text[i + 1] != '(' && text[i + 1] != '{'))
        {
            out += c;
            continue;
        }
        const char close = text[i + 1] == '(' ? ')' : '}';
        const std::size_t end = text.find(close, i + 2);
        if(end == std::string::npos || text.find('\n', i) < end)
        {
            error = "line " + std::to_string(line) + ": unterminated macro reference";
            return false;
        }
        std::string name = text.substr(i + 2, end - i - 2);
        std::string fallback;
        bool hasDefault = false;
        const std::size_t eq = name.find('=');
        if(eq != std::string::npos)
        {
            fallback = name.substr(eq + 1);
            name = name.substr(0, eq);
            hasDefault = true;
        }
        std::map<std::string, std::string>::const_iterator it = values.find(name);
        std::string value;
        if(it != values.end())
            value = it->second;
        else if(hasDefault)
            value = fallback;
        else
        {
            error = "line " + std::to_string(line) + ": macro $(" + name + ") is not defined";
            return false;
        }
        if(!expand(value, values, depth + 1, out, error))
            return false;
        i = end;
    }
    return true;
}

/**
 * @brief Names the EPICS calc engine knows (IOC/CalcEngine.h); case does not
 *        matter.
 */
bool isCalcWord(const std::string& word)
{
    static const char* const words[] = {
        "ABS", "SQR", "SQRT", "EXP", "LN", "LOG", "LOGE", "LOG10", "CEIL", "FLOOR", "NINT", "SIN", "COS",
        "TAN", "ASIN", "ACOS", "ATAN", "ATAN2", "SINH", "COSH", "TANH", "FMOD", "MIN", "MAX", "ISNAN",
        "ISINF", "FINITE", "PI", "D2R", "R2D", "RNDM", "NOT", "AND", "OR", "XOR"};
    std::string up(word);
    for(std::size_t i = 0; i < up.size(); ++i)
        up[i] = static_cast<char>(std::toupper(static_cast<unsigned char>(up[i])));
    for(std::size_t i = 0; i < sizeof(words) / sizeof(words[0]); ++i)
        if(up == words[i])
            return true;
    return false;
}

} // namespace

/**
 * @brief Turns "trip || !locked" into the calc expression "A||!B" with inputs
 * {trip, locked}: a small scanner reads the text left to right and
 *   - copies numbers unchanged (12, 1.5e-3, 0x1F)
 *   - replaces each PV short name by the next free letter A..L (the same
 *     name always gets the same letter)
 *   - keeps calc function names (ABS, MAX, ...) as they are
 *   - copies operators and brackets
 * The result is compiled once here; the engine only evaluates it.
 * needMonitored: a guard may only use monitored PVs (see PvSpec).
 */
bool compileExpression(const Definition& def, const std::string& text, bool needMonitored, Expression& out,
                       std::string& error)
{
    out = Expression();
    out.text = text;
    std::string calc;
    std::size_t i = 0;
    const std::size_t n = text.size();
    while(i < n)
    {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        if(std::isdigit(c) || (c == '.' && i + 1 < n && std::isdigit(static_cast<unsigned char>(text[i + 1]))))
        {
            // a number: decimal, exponent or 0x hex; copied unchanged
            std::size_t j = i;
            if(text[j] == '0' && j + 1 < n && (text[j + 1] == 'x' || text[j + 1] == 'X'))
            {
                j += 2;
                while(j < n && std::isxdigit(static_cast<unsigned char>(text[j])))
                    ++j;
            }
            else
            {
                while(j < n && (std::isdigit(static_cast<unsigned char>(text[j])) || text[j] == '.'))
                    ++j;
                if(j < n && (text[j] == 'e' || text[j] == 'E'))
                {
                    std::size_t k = j + 1;
                    if(k < n && (text[k] == '+' || text[k] == '-'))
                        ++k;
                    if(k < n && std::isdigit(static_cast<unsigned char>(text[k])))
                    {
                        j = k;
                        while(j < n && std::isdigit(static_cast<unsigned char>(text[j])))
                            ++j;
                    }
                }
            }
            calc.append(text, i, j - i);
            i = j;
            continue;
        }
        if(std::isalpha(c) || c == '_')
        {
            std::size_t j = i;
            while(j < n && (std::isalnum(static_cast<unsigned char>(text[j])) || text[j] == '_'))
                ++j;
            const std::string word = text.substr(i, j - i);
            const int pv = def.pvIndex(word);
            if(pv >= 0)
            {
                if(needMonitored && !def.pvs[pv].monitor)
                {
                    error = "'" + word + "' is used in a guard but is not monitored (add \"monitor\": true)";
                    return false;
                }
                int slot = -1;
                for(std::size_t k = 0; k < out.inputs.size(); ++k)
                    if(out.inputs[k] == pv)
                        slot = static_cast<int>(k);
                if(slot < 0)
                {
                    if(static_cast<int>(out.inputs.size()) >= kMaxCalcInputs)
                    {
                        error = "more than 12 PV names in one expression (the calc inputs A to L)";
                        return false;
                    }
                    out.inputs.push_back(pv);
                    slot = static_cast<int>(out.inputs.size()) - 1;
                }
                calc += static_cast<char>('A' + slot);
            }
            else if(isCalcWord(word))
                calc += word;
            else
            {
                error = "unknown name '" + word + "' (not a PV name in \"pvs\" and not a calc function)";
                return false;
            }
            i = j;
            continue;
        }
        calc += text[i];
        ++i;
    }
    // The EPICS calc engine checks the syntax (brackets, operators).
    std::shared_ptr<paras::CalcExpression> e(new paras::CalcExpression());
    std::string calcError;
    if(!e->compile(calc, calcError))
    {
        error = "expression does not compile: " + calcError;
        return false;
    }
    out.calcText = calc;
    out.calc = e;
    return true;
}

namespace {

/**
 * @brief Holds what the whole load needs: the Definition being filled, where
 *        the error text goes, and where_ (the part being read now) for
 *        messages.
 *
 * Every function returns false after fail() has written the error; the callers
 * just return false in turn, so the first error stops the load.
 */
class Loader
{
public:
    /**
     * @brief A loader filling `def`; errors go to `error`, BSP names are
     *        checked with `functions`; `seq` names the file for messages.
     */
    Loader(Definition& def, std::string& error, const FunctionCheck& functions, const std::string& seq)
        : def_(def), error_(error), functions_(functions), seq_(seq) {}

    bool load(const paras::JsonValue& root);

private:
    Definition& def_;
    std::string& error_;
    const FunctionCheck& functions_;
    std::string seq_;
    std::string where_;

    /**
     * @brief Record the error `what` with the file and the place being read.
     *
     * @return false
     */
    bool fail(const std::string& what)
    {
        error_ = def_.source + ": " + (where_.empty() ? "" : where_ + ": ") + what;
        return false;
    }
    bool onlyKeys(const paras::JsonValue& v, const std::set<std::string>& allowed, const char* what);
    bool getString(const paras::JsonValue& obj, const char* key, std::string& out, bool required);
    bool getDuration(const paras::JsonValue& obj, const char* key, int64_t& ms);
    bool stateRef(const paras::JsonValue& obj, const char* key, int& out);
    bool loadPv(const std::string& name, const paras::JsonValue& v);
    bool loadAction(const paras::JsonValue& v, Action& a);
    bool loadTransition(const paras::JsonValue& v, Transition& t);
    void usePv(State& s, int pv);
};

/**
 * @brief A misspelt key ("guars") is an error, not silently ignored: otherwise
 *        a safety guard could vanish without anyone noticing.
 */
bool Loader::onlyKeys(const paras::JsonValue& v, const std::set<std::string>& allowed, const char* what)
{
    for(std::size_t i = 0; i < v.members.size(); ++i)
        if(!allowed.count(v.members[i].first))
            return fail(std::string("unknown key \"") + v.members[i].first + "\" in " + what);
    return true;
}

/** @brief The string `key` of `obj` (an error when required and missing). */
bool Loader::getString(const paras::JsonValue& obj, const char* key, std::string& out, bool required)
{
    const paras::JsonValue* v = obj.get(key);
    if(!v)
        return required ? fail(std::string("\"") + key + "\" is missing") : true;
    if(v->type != paras::JsonValue::STRING)
        return fail(std::string("\"") + key + "\" must be a string");
    out = v->text;
    return true;
}

/** @brief The duration `key` of `obj` ("2 s", "500 ms"), if present. */
bool Loader::getDuration(const paras::JsonValue& obj, const char* key, int64_t& ms)
{
    const paras::JsonValue* v = obj.get(key);
    if(!v)
        return true;
    if(v->type == paras::JsonValue::NUMBER)
    {
        if(!(v->number >= 0) || v->number > 9.0e12)
            return fail(std::string("\"") + key + "\" must be a time of 0 or more");
        ms = static_cast<int64_t>(std::llround(v->number * 1000.0));
        return true;
    }
    if(v->type != paras::JsonValue::STRING || !parseDuration(v->text, ms))
        return fail(std::string("\"") + key + "\" is not a time (for example \"2 s\", \"500 ms\", \"1 min\")");
    return true;
}

/** @brief The state named by `key` of `obj`, as an index. */
bool Loader::stateRef(const paras::JsonValue& obj, const char* key, int& out)
{
    std::string name;
    if(!getString(obj, key, name, false))
        return false;
    if(name.empty())
        return true;
    out = def_.stateIndex(name);
    if(out < 0)
        return fail(std::string("\"") + key + "\" names state '" + name + "', which does not exist");
    return true;
}

/**
 * @brief A PV entry is either just the PV name ("run": "M1R1:LLRF:RUN") or an
 *        object with options.
 *
 * The short name must be usable in an expression, so it follows identifier
 * rules and may not be a calc function name.
 */
bool Loader::loadPv(const std::string& name, const paras::JsonValue& v)
{
    where_ = "pvs." + name;
    if(name.empty() || !(std::isalpha(static_cast<unsigned char>(name[0])) || name[0] == '_'))
        return fail("a PV name must start with a letter or _");
    for(std::size_t i = 0; i < name.size(); ++i)
        if(!(std::isalnum(static_cast<unsigned char>(name[i])) || name[i] == '_'))
            return fail("a PV name may hold only letters, digits and _");
    if(isCalcWord(name))
        return fail("'" + name + "' is a calc function name; choose another");
    PvSpec p;
    p.name = name;
    if(v.type == paras::JsonValue::STRING)
        p.pv = v.text;
    else if(v.type == paras::JsonValue::OBJECT)
    {
        static const std::set<std::string> keys = {"pv", "field", "monitor", "queue", "doc"};
        if(!onlyKeys(v, keys, "a PV") || !getString(v, "pv", p.pv, true) || !getString(v, "field", p.field, false) ||
           !getString(v, "doc", p.doc, false))
            return false;
        if(const paras::JsonValue* m = v.get("monitor"))
        {
            if(m->type != paras::JsonValue::BOOL)
                return fail("\"monitor\" must be true or false");
            p.monitor = m->boolean;
        }
        if(const paras::JsonValue* q = v.get("queue"))
        {
            if(q->type != paras::JsonValue::NUMBER || q->number < 1 || q->number > 100000 ||
               q->number != std::floor(q->number))
                return fail("\"queue\" must be a whole number from 1 to 100000");
            p.queue = static_cast<unsigned>(q->number);
        }
    }
    else
        return fail("must be a PV name or an object with \"pv\"");
    if(p.pv.empty())
        return fail("the PV name is empty");
    def_.pvs.push_back(p);
    return true;
}

/**
 * @brief Remembers which PVs a state uses (in actions and guards).
 *
 * When one of them disconnects while the machine is in that state, the state is
 * left (rule 10); other PVs may come and go.
 */
void Loader::usePv(State& s, int pv)
{
    for(std::size_t i = 0; i < s.pvsUsed.size(); ++i)
        if(s.pvsUsed[i] == pv)
            return;
    s.pvsUsed.push_back(pv);
}

/**
 * @brief One action: exactly one of put, get, call or log, with its options.
 */
bool Loader::loadAction(const paras::JsonValue& v, Action& a)
{
    if(v.type != paras::JsonValue::OBJECT)
        return fail("an action must be an object");
    const int kinds = (v.get("put") ? 1 : 0) + (v.get("get") ? 1 : 0) + (v.get("call") ? 1 : 0) + (v.get("log") ? 1 : 0);
    if(kinds != 1)
        return fail("an action needs exactly one of \"put\", \"get\", \"call\" or \"log\"");
    if(!getString(v, "doc", a.doc, false) || !getDuration(v, "timeout", a.timeoutMs))
        return false;
    if(v.get("put"))
    {
        static const std::set<std::string> keys = {"put", "value", "calc", "wait", "timeout", "doc"};
        if(!onlyKeys(v, keys, "a put"))
            return false;
        a.kind = Action::PUT;
        std::string name;
        if(!getString(v, "put", name, true))
            return false;
        a.pv = def_.pvIndex(name);
        if(a.pv < 0)
            return fail("put to '" + name + "', which is not in \"pvs\"");
        const paras::JsonValue* value = v.get("value");
        const paras::JsonValue* calc = v.get("calc");
        if((value != 0) == (calc != 0))
            return fail("a put needs exactly one of \"value\" or \"calc\"");
        if(value)
        {
            if(value->type == paras::JsonValue::NUMBER)
                a.number = value->number;
            else if(value->type == paras::JsonValue::BOOL)
                a.number = value->boolean ? 1 : 0;
            else if(value->type == paras::JsonValue::STRING)
            {
                a.isString = true;
                a.text = value->text;
            }
            else
                return fail("\"value\" must be a number, true/false or a string");
        }
        else
        {
            if(calc->type != paras::JsonValue::STRING)
                return fail("\"calc\" must be a string");
            std::string e;
            if(!compileExpression(def_, calc->text, false, a.calc, e))
                return fail("calc '" + calc->text + "': " + e);
            a.hasCalc = true;
        }
        if(const paras::JsonValue* w = v.get("wait"))
        {
            if(w->type != paras::JsonValue::BOOL)
                return fail("\"wait\" must be true or false");
            a.wait = w->boolean;
        }
        return true;
    }
    if(v.get("get"))
    {
        static const std::set<std::string> keys = {"get", "timeout", "doc"};
        if(!onlyKeys(v, keys, "a get"))
            return false;
        a.kind = Action::GET;
        std::string name;
        if(!getString(v, "get", name, true))
            return false;
        a.pv = def_.pvIndex(name);
        if(a.pv < 0)
            return fail("get of '" + name + "', which is not in \"pvs\"");
        return true;
    }
    if(v.get("call"))
    {
        static const std::set<std::string> keys = {"call", "args", "timeout", "doc"};
        if(!onlyKeys(v, keys, "a call"))
            return false;
        a.kind = Action::CALL;
        if(!getString(v, "call", a.function, true))
            return false;
        if(functions_ && !functions_(a.function))
            return fail("call of '" + a.function + "', which is not a registered BSP function");
        if(const paras::JsonValue* args = v.get("args"))
        {
            if(args->type != paras::JsonValue::ARRAY)
                return fail("\"args\" must be a list of numbers");
            for(std::size_t i = 0; i < args->items.size(); ++i)
            {
                if(args->items[i].type != paras::JsonValue::NUMBER)
                    return fail("\"args\" must be a list of numbers");
                a.args.push_back(args->items[i].number);
            }
        }
        return true;
    }
    static const std::set<std::string> keys = {"log", "doc"};
    if(!onlyKeys(v, keys, "a log"))
        return false;
    a.kind = Action::LOG;
    return getString(v, "log", a.text, true);
}

/**
 * @brief One transition: guard (and held), after, or command, and its target
 *        state.
 */
bool Loader::loadTransition(const paras::JsonValue& v, Transition& t)
{
    if(v.type != paras::JsonValue::OBJECT)
        return fail("a transition must be an object");
    static const std::set<std::string> keys = {"guard", "held", "after", "command", "to", "doc"};
    if(!onlyKeys(v, keys, "a transition") || !getString(v, "doc", t.doc, false))
        return false;
    const int kinds = (v.get("guard") ? 1 : 0) + (v.get("after") ? 1 : 0) + (v.get("command") ? 1 : 0);
    if(kinds != 1)
        return fail("a transition needs exactly one of \"guard\", \"after\" or \"command\"");
    std::string to;
    if(!getString(v, "to", to, true))
        return false;
    t.to = def_.stateIndex(to);
    if(t.to < 0)
        return fail("\"to\" names state '" + to + "', which does not exist");
    if(v.get("held") && !v.get("guard"))
        return fail("\"held\" goes only with a \"guard\"");
    if(v.get("guard"))
    {
        t.trigger = Transition::GUARD;
        std::string text;
        if(!getString(v, "guard", text, true) || !getDuration(v, "held", t.heldMs))
            return false;
        std::string e;
        if(!compileExpression(def_, text, true, t.guard, e))
            return fail("guard '" + text + "': " + e);
        if(t.guard.inputs.empty())
            return fail("guard '" + text + "' uses no PV; use \"after\" for a time");
        return true;
    }
    if(v.get("after"))
    {
        t.trigger = Transition::AFTER;
        if(!getDuration(v, "after", t.afterMs))
            return false;
        return true;
    }
    t.trigger = Transition::COMMAND;
    if(!getString(v, "command", t.command, true))
        return false;
    if(t.command.empty() || t.command.size() > 39)
        return fail("a command name must have 1 to 39 characters (it is written to a stringout)");
    for(std::size_t i = 0; i < t.command.size(); ++i)
        if(!(std::isalnum(static_cast<unsigned char>(t.command[i])) || t.command[i] == '_' || t.command[i] == '-'))
            return fail("a command name may hold only letters, digits, _ and -");
    bool known = false;
    for(std::size_t i = 0; i < def_.commands.size(); ++i)
        known = known || def_.commands[i] == t.command;
    if(!known)
        def_.commands.push_back(t.command);
    return true;
}

/**
 * @brief The whole definition: machine, status, start, PVs, states and failure
 *        targets, then the cross-checks.
 */
bool Loader::load(const paras::JsonValue& root)
{
    if(root.type != paras::JsonValue::OBJECT)
        return fail("the file must hold one JSON object");
    static const std::set<std::string> keys = {"machine", "status", "start", "pvs", "states", "on_disconnect",
                                               "on_put_failure", "on_fault", "doc"};
    if(!onlyKeys(root, keys, "the machine") || !getString(root, "machine", def_.machine, true) ||
       !getString(root, "doc", def_.doc, false))
        return false;
    if(def_.machine.empty())
        return fail("\"machine\" is empty");
    if(!getString(root, "status", def_.status, false))
        return false;

    // PVs
    if(const paras::JsonValue* pvs = root.get("pvs"))
    {
        if(pvs->type != paras::JsonValue::OBJECT)
            return fail("\"pvs\" must be an object of short name to PV");
        for(std::size_t i = 0; i < pvs->members.size(); ++i)
        {
            if(def_.pvIndex(pvs->members[i].first) >= 0)
                return fail("PV name '" + pvs->members[i].first + "' appears twice");
            if(!loadPv(pvs->members[i].first, pvs->members[i].second))
                return false;
        }
        where_.clear();
    }

    // Two passes over "states": first only the names (so a transition can go
    // to a state defined later in the file), then each state's content.
    // states: names first, so transitions can name any state
    const paras::JsonValue* states = root.get("states");
    if(!states || states->type != paras::JsonValue::OBJECT || states->members.empty())
        return fail("\"states\" must be an object with at least one state");
    for(std::size_t i = 0; i < states->members.size(); ++i)
    {
        if(def_.stateIndex(states->members[i].first) >= 0)
            return fail("state '" + states->members[i].first + "' appears twice");
        if(states->members[i].first.empty() || states->members[i].first.size() > 39)
            return fail("a state name must have 1 to 39 characters (it is shown in a stringin)");
        State s;
        s.name = states->members[i].first;
        def_.states.push_back(s);
    }

    std::string start;
    if(!getString(root, "start", start, true))
        return false;
    def_.start = def_.stateIndex(start);
    if(def_.start < 0)
        return fail("\"start\" names state '" + start + "', which does not exist");
    if(!stateRef(root, "on_disconnect", def_.onDisconnect) || !stateRef(root, "on_put_failure", def_.onPutFailure) ||
       !stateRef(root, "on_fault", def_.onFault))
        return false;

    for(std::size_t i = 0; i < states->members.size(); ++i)
    {
        State& s = def_.states[i];
        const paras::JsonValue& v = states->members[i].second;
        where_ = "state " + s.name;
        if(v.type != paras::JsonValue::OBJECT)
            return fail("a state must be an object");
        static const std::set<std::string> skeys = {"entry", "when", "on_disconnect", "on_put_failure", "doc"};
        if(!onlyKeys(v, skeys, "a state") || !getString(v, "doc", s.doc, false) ||
           !stateRef(v, "on_disconnect", s.onDisconnect) || !stateRef(v, "on_put_failure", s.onPutFailure))
            return false;
        if(const paras::JsonValue* entry = v.get("entry"))
        {
            if(entry->type != paras::JsonValue::ARRAY)
                return fail("\"entry\" must be a list of actions");
            for(std::size_t k = 0; k < entry->items.size(); ++k)
            {
                where_ = "state " + s.name + ", entry action " + std::to_string(k + 1);
                Action a;
                if(!loadAction(entry->items[k], a))
                    return false;
                if(a.pv >= 0)
                    usePv(s, a.pv);
                for(std::size_t m = 0; m < a.calc.inputs.size(); ++m)
                    usePv(s, a.calc.inputs[m]);
                s.entry.push_back(a);
            }
        }
        if(const paras::JsonValue* when = v.get("when"))
        {
            if(when->type != paras::JsonValue::ARRAY)
                return fail("\"when\" must be a list of transitions");
            for(std::size_t k = 0; k < when->items.size(); ++k)
            {
                where_ = "state " + s.name + ", transition " + std::to_string(k + 1);
                Transition t;
                if(!loadTransition(when->items[k], t))
                    return false;
                for(std::size_t m = 0; m < t.guard.inputs.size(); ++m)
                    usePv(s, t.guard.inputs[m]);
                s.transitions.push_back(t);
            }
        }
        where_ = "state " + s.name;
        bool acts = false;
        for(std::size_t k = 0; k < s.entry.size(); ++k)
            acts = acts || s.entry[k].kind != Action::LOG;
        // Safety rules checked at load time: a state that writes to the plant must
        // say where to go if a write fails, and a state that reads PVs must say
        // where to go if they disconnect. A file cannot leave that undecided.
        if(acts && s.onPutFailure < 0 && def_.onPutFailure < 0)
            return fail("has actions that can fail but no \"on_put_failure\" (here or for the machine)");
        if(!s.pvsUsed.empty() && s.onDisconnect < 0 && def_.onDisconnect < 0)
            return fail("uses PVs but has no \"on_disconnect\" (here or for the machine)");
    }
    where_.clear();
    if(def_.onFault < 0)
        def_.onFault = def_.onPutFailure >= 0 ? def_.onPutFailure : def_.onDisconnect;
    if(def_.status.empty())
        def_.status = seq_ + def_.machine + ":";
    return true;
}

} // namespace

bool expandMacros(const std::string& text, const std::string& source, const std::string& macros,
                  std::string& out, std::string& seq, std::string& error)
{
    // SEQ: from the macros, else the environment, else "SEQ:"
    std::string all = macros;
    bool hasSeq = false;
    seq.clear();
    {
        std::size_t i = 0;
        while(i <= all.size())
        {
            std::size_t comma = all.find(',', i);
            if(comma == std::string::npos)
                comma = all.size();
            std::string item = all.substr(i, comma - i);
            std::size_t a = 0;
            while(a < item.size() && std::isspace(static_cast<unsigned char>(item[a])))
                ++a;
            if(item.compare(a, 4, "SEQ=") == 0)
            {
                hasSeq = true;
                seq = item.substr(a + 4);
            }
            i = comma + 1;
        }
    }
    if(!hasSeq)
    {
        const char* env = std::getenv("SEQ");
        seq = env ? env : "SEQ:";
        all = "SEQ=" + seq + (all.empty() ? "" : "," + all);
    }
    std::string macroError;
    std::map<std::string, std::string> values;
    if(!parseMacros(all, values, macroError) || !expand(text, values, 0, out, macroError))
    {
        error = source + ": " + macroError;
        return false;
    }
    return true;
}

bool loadText(const std::string& text, const std::string& source, const std::string& macros, Definition& out,
              std::string& error, const FunctionCheck& functionExists)
{
    out = Definition();
    out.source = source;
    std::string expanded, seq;
    if(!expandMacros(text, source, macros, expanded, seq, error))
        return false;
    paras::JsonValue root;
    std::string jsonError;
    if(!paras::parseJson(expanded, root, jsonError))
    {
        error = source + ": not valid JSON: " + jsonError;
        return false;
    }
    Loader loader(out, error, functionExists, seq);
    return loader.load(root);
}

/**
 * @brief Load a machine definition from the JSON file `path` with `macros`.
 *
 * @return false with `error` (file, place and reason)
 */
bool loadFile(const std::string& path, const std::string& macros, Definition& out, std::string& error,
              const FunctionCheck& functionExists)
{
    std::ifstream file(path.c_str());
    if(!file)
    {
        error = path + ": cannot open the file";
        return false;
    }
    std::ostringstream text;
    text << file.rdbuf();
    return loadText(text.str(), path, macros, out, error, functionExists);
}

} // namespace pseq
