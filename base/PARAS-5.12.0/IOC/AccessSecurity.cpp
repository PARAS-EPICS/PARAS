// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file AccessSecurity.cpp
 * @brief The .acf parser and the access check (AccessSecurity.h).
 *
 * The grammar is asLib's (EPICS Application Developer's Guide, "Access
 * Security"):
 *
 *   file   := { UAG(name) { names } | HAG(name) { names } | ASG(name) { asg } }
 *   asg    := { INPx(pv) | RULE(level, access[, TRAPWRITE|NOTRAPWRITE]) [ { rule } ] }
 *   rule   := { UAG(names) | HAG(names) | CALC("expr") | METHOD(...) | ... }
 *
 * Names may be quoted ("a b") or bare; '#' starts a comment; a comma
 * separates list items.
 */
#include "AccessSecurity.h"
#include "OSAL/OSALMutex.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <sstream>

namespace paras {
namespace as {

/** @brief "NONE", "READ", "WRITE" or "RPC". */
const char* accessName(Access access)
{
    switch(access)
    {
    case ACCESS_READ:  return "READ";
    case ACCESS_WRITE: return "WRITE";
    case ACCESS_RPC:   return "RPC";
    default:           return "NONE";
    }
}

int fieldLevel(const std::string& field)
{
    return field.empty() || field == "VAL" ? 0 : 1;
}

namespace {

/** @brief `s` in lower case (host names compare without case). */
std::string lower(const std::string& s)
{
    std::string out(s);
    for(std::size_t i = 0; i < out.size(); ++i)
        out[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(out[i])));
    return out;
}

/**
 * @brief Tokens: punctuation ( ) { } , as single characters, quoted strings
 *        (the quotes removed), and bare words.
 *
 * Line numbers for the error messages.
 */
class Lexer
{
public:
    /** @brief A lexer over `text`, from line 1. */
    explicit Lexer(const std::string& text) : s_(text), p_(0), line_(1) {}
    /** @brief The line the lexer is on, for error messages. */
    int line() const { return line_; }

    /**
     * @brief The next token: a word, a quoted string (`quoted` true) or one of
     *        ( ) { } ,.
     *
     * @return false at the end of the text or on an error (lexError())
     */
    bool next(std::string& token, bool& quoted)
    {
        skip();
        quoted = false;
        token.clear();
        if(p_ >= s_.size())
            return false;
        const char c = s_[p_];
        if(c == '(' || c == ')' || c == '{' || c == '}' || c == ',')
        {
            token = std::string(1, c);
            ++p_;
            return true;
        }
        if(c == '"')
        {
            quoted = true;
            ++p_;
            while(p_ < s_.size() && s_[p_] != '"')
            {
                if(s_[p_] == '\\' && p_ + 1 < s_.size())
                    ++p_;
                if(s_[p_] == '\n')
                    ++line_;
                token += s_[p_++];
            }
            if(p_ >= s_.size())
            {
                error_ = "unterminated string";
                return false;
            }
            ++p_;
            return true;
        }
        while(p_ < s_.size())
        {
            const char d = s_[p_];
            if(std::isspace(static_cast<unsigned char>(d)) || d == '(' || d == ')' || d == '{' ||
               d == '}' || d == ',' || d == '"' || d == '#')
                break;
            token += d;
            ++p_;
        }
        return true;
    }

    /** @brief Look at the next token without taking it. */
    bool peek(std::string& token)
    {
        const std::size_t p = p_;
        const int l = line_;
        bool q = false;
        const bool ok = next(token, q);
        p_ = p;
        line_ = l;
        return ok;
    }

    /**
     * @brief Why the last next() failed (an unterminated string), or empty.
     */
    const std::string& lexError() const { return error_; }

private:
    /** @brief Skip blanks, new lines (counted) and # comments. */
    void skip()
    {
        while(p_ < s_.size())
        {
            const char c = s_[p_];
            if(c == '\n')
            {
                ++line_;
                ++p_;
            }
            else if(std::isspace(static_cast<unsigned char>(c)))
                ++p_;
            else if(c == '#')
                while(p_ < s_.size() && s_[p_] != '\n')
                    ++p_;
            else
                break;
        }
    }

    const std::string& s_;
    std::size_t p_;
    int line_;
    std::string error_;
};

/**
 * @brief Parses `.acf` text: UAG, HAG and ASG blocks with their RULEs, as EPICS
 *        asLib does.
 */
class Parser
{
public:
    /**
     * @brief A parser of `text`; warnings (accepted but unsupported entries) go
     *        to `warnings` when not null.
     */
    Parser(const std::string& text, std::vector<std::string>* warnings)
        : lex_(text), warnings_(warnings) {}

    std::string error;

    /**
     * @brief Record the error `what` with the current line.
     *
     * @return false, so a caller can return fail(...)
     */
    bool fail(const std::string& what)
    {
        std::ostringstream o;
        o << "line " << lex_.line() << ": " << what;
        error = o.str();
        return false;
    }

    /** @brief Add the warning `what`, with the current line. */
    void warn(const std::string& what)
    {
        if(warnings_ == 0)
            return;
        std::ostringstream o;
        o << "line " << lex_.line() << ": " << what;
        warnings_->push_back(o.str());
    }

    /**
     * @brief The next token must be the punctuation `want`.
     *
     * @return false with an error otherwise
     */
    bool expect(const char* want)
    {
        std::string t;
        bool q = false;
        if(!lex_.next(t, q) || q || t != want)
            return fail(std::string("expected '") + want + "'" + (t.empty() ? std::string() : ", got '" + t + "'"));
        return true;
    }

    /**
     * @brief The next token must be a word or a quoted string (`what` names it
     *        in the error).
     */
    bool word(std::string& out, const char* what)
    {
        bool q = false;
        if(!lex_.next(out, q))
            return fail(std::string("missing ") + what);
        if(!q && (out == "(" || out == ")" || out == "{" || out == "}" || out == ","))
            return fail(std::string("expected ") + what + ", got '" + out + "'");
        return true;
    }

    /** @brief "( name )" */
    bool oneName(std::string& name)
    {
        return expect("(") && word(name, "a name") && expect(")");
    }

    /**
     * @brief "( a, b, ... )" or "{ a, b, ... }": one or more names, comma
     *        separated (an empty {} list is allowed for UAG/HAG definitions).
     */
    bool nameList(const char* open, const char* close, std::vector<std::string>& out, bool allowEmpty)
    {
        if(!expect(open))
            return false;
        std::string t;
        if(lex_.peek(t) && t == close)
        {
            expect(close);
            return allowEmpty ? true : fail("empty list");
        }
        for(;;)
        {
            std::string name;
            if(!word(name, "a name"))
                return false;
            out.push_back(name);
            bool q = false;
            if(!lex_.next(t, q))
                return fail(std::string("missing '") + close + "'");
            if(t == close && !q)
                return true;
            if(t != "," || q)
                return fail(std::string("expected ',' or '") + close + "', got '" + t + "'");
        }
    }

    /**
     * @brief The whole file: every UAG(name) {users}, HAG(name) {hosts} and
     *        ASG(name) {rules}.
     *
     * @return false at the first syntax error
     */
    bool parse(std::map<std::string, std::vector<std::string> >& uags,
               std::map<std::string, std::vector<std::string> >& hags,
               std::map<std::string, std::vector<Config::Rule> >& asgs)
    {
        std::string t;
        bool q = false;
        while(lex_.next(t, q))
        {
            if(q)
                return fail("unexpected string \"" + t + "\"");
            if(t == "UAG" || t == "HAG")
            {
                std::string name;
                std::vector<std::string> members;
                if(!oneName(name) || !nameList("{", "}", members, true))
                    return false;
                std::vector<std::string>& list = (t == "UAG" ? uags : hags)[name];
                for(std::size_t i = 0; i < members.size(); ++i)
                    list.push_back(t == "HAG" ? lower(members[i]) : members[i]);
                continue;
            }
            if(t == "ASG")
            {
                std::string name;
                if(!oneName(name) || !expect("{"))
                    return false;
                std::vector<Config::Rule>& rules = asgs[name];
                if(!asgBody(rules, uags, hags))
                    return false;
                continue;
            }
            return fail("unexpected '" + t + "' (UAG, HAG or ASG expected)");
        }
        if(!lex_.lexError().empty())
            return fail(lex_.lexError());
        return true;
    }

private:
    /**
     * @brief The body of an ASG: INPx(...) entries (accepted, with a warning)
     *        and RULEs, up to the closing }.
     */
    bool asgBody(std::vector<Config::Rule>& rules,
                 const std::map<std::string, std::vector<std::string> >& uags,
                 const std::map<std::string, std::vector<std::string> >& hags)
    {
        std::string t;
        bool q = false;
        for(;;)
        {
            if(!lex_.next(t, q))
                return fail("missing '}' at the end of the ASG");
            if(t == "}" && !q)
                return true;
            if(!q && t.size() == 4 && t.compare(0, 3, "INP") == 0 && t[3] >= 'A' && t[3] <= 'L')
            {
                std::string pv;
                if(!oneName(pv))
                    return false;
                warn(t + "(" + pv + "): ASG inputs are not implemented; rules with CALC never apply");
                continue;
            }
            if(!q && t == "RULE")
            {
                Config::Rule rule;
                if(!ruleHead(rule))
                    return false;
                std::string n;
                if(lex_.peek(n) && n == "{")
                {
                    expect("{");
                    if(!ruleBody(rule, uags, hags))
                        return false;
                }
                rules.push_back(rule);
                continue;
            }
            return fail("unexpected '" + t + "' in ASG (RULE or INPx expected)");
        }
    }

    /** @brief "(level, access[, TRAPWRITE|NOTRAPWRITE])" */
    bool ruleHead(Config::Rule& rule)
    {
        std::string level, access, t;
        bool q = false;
        if(!expect("(") || !word(level, "the rule level"))
            return false;
        char* end = 0;
        const long l = std::strtol(level.c_str(), &end, 10);
        if(end == level.c_str() || *end != '\0' || l < 0)
            return fail("rule level '" + level + "' is not a number 0, 1, ...");
        rule.level = static_cast<int>(l);
        if(!expect(",") || !word(access, "NONE, READ, WRITE or RPC"))
            return false;
        if(access == "NONE") rule.access = ACCESS_NONE;
        else if(access == "READ") rule.access = ACCESS_READ;
        else if(access == "WRITE") rule.access = ACCESS_WRITE;
        else if(access == "RPC") rule.access = ACCESS_RPC;
        else
            return fail("access '" + access + "' (NONE, READ, WRITE or RPC expected)");
        if(!lex_.next(t, q))
            return fail("missing ')' after RULE");
        if(t == "," && !q)
        {
            std::string trap;
            if(!word(trap, "TRAPWRITE or NOTRAPWRITE"))
                return false;
            if(trap == "TRAPWRITE")
                warn("TRAPWRITE: put logging is not implemented");
            else if(trap != "NOTRAPWRITE")
                return fail("'" + trap + "' (TRAPWRITE or NOTRAPWRITE expected)");
            if(!lex_.next(t, q))
                return fail("missing ')' after RULE");
        }
        if(t != ")" || q)
            return fail("expected ')' after RULE, got '" + t + "'");
        return true;
    }

    /**
     * @brief The body of a RULE: UAG(...), HAG(...), and
     *        CALC/METHOD/AUTHORITY/PROTOCOL (accepted; such a rule never
     *        applies).
     */
    bool ruleBody(Config::Rule& rule,
                  const std::map<std::string, std::vector<std::string> >& uags,
                  const std::map<std::string, std::vector<std::string> >& hags)
    {
        std::string t;
        bool q = false;
        for(;;)
        {
            if(!lex_.next(t, q))
                return fail("missing '}' at the end of the RULE");
            if(t == "}" && !q)
                return true;
            if(!q && (t == "UAG" || t == "HAG"))
            {
                std::vector<std::string> names;
                if(!nameList("(", ")", names, false))
                    return false;
                const std::map<std::string, std::vector<std::string> >& defined = t == "UAG" ? uags : hags;
                for(std::size_t i = 0; i < names.size(); ++i)
                    if(defined.find(names[i]) == defined.end())
                        return fail(t + "(" + names[i] + ") is not defined above");
                std::vector<std::string>& into = t == "UAG" ? rule.uags : rule.hags;
                into.insert(into.end(), names.begin(), names.end());
                continue;
            }
            if(!q && t == "CALC")
            {
                std::string expr;
                if(!oneName(expr))
                    return false;
                warn("CALC(\"" + expr + "\"): not implemented; this rule never applies");
                rule.neverApplies = true;
                continue;
            }
            if(!q && (t == "METHOD" || t == "AUTHORITY" || t == "PROTOCOL"))
            {
                std::vector<std::string> names;
                if(!nameList("(", ")", names, false))
                    return false;
                warn(t + ": Secure PVA rule conditions are not implemented; this rule never applies");
                rule.neverApplies = true;
                continue;
            }
            return fail("unexpected '" + t + "' in RULE (UAG, HAG or CALC expected)");
        }
    }

    Lexer lex_;
    std::vector<std::string>* warnings_;
};

} // namespace

bool Config::parse(const std::string& text, std::string& error, std::vector<std::string>* warnings)
{
    uags_.clear();
    hags_.clear();
    asgs_.clear();
    Parser p(text, warnings);
    if(!p.parse(uags_, hags_, asgs_))
    {
        error = p.error;
        uags_.clear();
        hags_.clear();
        asgs_.clear();
        return false;
    }
    /* As asLib: a file without ASG(DEFAULT) gets an empty one, so records
     * not in a named group are not accessible. */
    asgs_["DEFAULT"];
    return true;
}

/** @brief True when `user` is listed in UAG `uag` (exact match). */
bool Config::inUag(const std::string& uag, const std::string& user) const
{
    std::map<std::string, std::vector<std::string> >::const_iterator it = uags_.find(uag);
    return it != uags_.end() && std::find(it->second.begin(), it->second.end(), user) != it->second.end();
}

/** @brief True when `host` is listed in HAG `hag` (without case). */
bool Config::inHag(const std::string& hag, const std::string& host) const
{
    std::map<std::string, std::vector<std::string> >::const_iterator it = hags_.find(hag);
    return it != hags_.end() && std::find(it->second.begin(), it->second.end(), lower(host)) != it->second.end();
}

Access Config::access(const std::string& asg, int level, const std::string& user, const std::string& host) const
{
    std::map<std::string, std::vector<Rule> >::const_iterator g = asgs_.find(asg);
    if(asg.empty() || g == asgs_.end())
        g = asgs_.find("DEFAULT");
    if(g == asgs_.end())
        return ACCESS_NONE;
    Access best = ACCESS_NONE;
    for(std::size_t i = 0; i < g->second.size(); ++i)
    {
        const Rule& r = g->second[i];
        if(r.neverApplies || r.level < level || r.access <= best)
            continue;
        bool userOk = r.uags.empty();
        for(std::size_t u = 0; u < r.uags.size() && !userOk; ++u)
            userOk = inUag(r.uags[u], user);
        bool hostOk = r.hags.empty();
        for(std::size_t h = 0; h < r.hags.size() && !hostOk; ++h)
            hostOk = inHag(r.hags[h], host);
        if(userOk && hostOk)
            best = r.access;
    }
    return best;
}

std::string Config::report() const
{
    std::ostringstream o;
    for(std::map<std::string, std::vector<std::string> >::const_iterator it = uags_.begin(); it != uags_.end(); ++it)
    {
        o << "UAG(" << it->first << ") {";
        for(std::size_t i = 0; i < it->second.size(); ++i)
            o << (i ? ", " : " ") << it->second[i];
        o << " }\n";
    }
    for(std::map<std::string, std::vector<std::string> >::const_iterator it = hags_.begin(); it != hags_.end(); ++it)
    {
        o << "HAG(" << it->first << ") {";
        for(std::size_t i = 0; i < it->second.size(); ++i)
            o << (i ? ", " : " ") << it->second[i];
        o << " }\n";
    }
    for(std::map<std::string, std::vector<Rule> >::const_iterator it = asgs_.begin(); it != asgs_.end(); ++it)
    {
        o << "ASG(" << it->first << ") {\n";
        for(std::size_t i = 0; i < it->second.size(); ++i)
        {
            const Rule& r = it->second[i];
            o << "    RULE(" << r.level << ", " << accessName(r.access) << ")";
            if(!r.uags.empty() || !r.hags.empty() || r.neverApplies)
            {
                o << " {";
                for(std::size_t u = 0; u < r.uags.size(); ++u)
                    o << (u ? ", " : " UAG(") << r.uags[u];
                if(!r.uags.empty())
                    o << ")";
                for(std::size_t h = 0; h < r.hags.size(); ++h)
                    o << (h ? ", " : " HAG(") << r.hags[h];
                if(!r.hags.empty())
                    o << ")";
                if(r.neverApplies)
                    o << " (never applies: CALC or Secure PVA condition)";
                o << " }";
            }
            o << "\n";
        }
        o << "}\n";
    }
    return o.str();
}

namespace {
/** @brief The mutex around the installed configuration. */
pva::osal::IMutex* configMutex()
{
    static pva::osal::IMutex* m = pva::osal::createMutex();
    return m;
}
/** @brief The installed configuration (null: access security off). */
std::shared_ptr<const Config>& current()
{
    static std::shared_ptr<const Config> c;
    return c;
}
} // namespace

/** @brief The one AccessSecurity of the process. */
AccessSecurity& AccessSecurity::instance()
{
    static AccessSecurity a;
    return a;
}

void AccessSecurity::install(std::shared_ptr<const Config> config)
{
    pva::osal::LockGuard lock(*configMutex());
    current() = config;
}

/** @brief The installed configuration, or null when access security is off. */
std::shared_ptr<const Config> AccessSecurity::config() const
{
    pva::osal::LockGuard lock(*configMutex());
    return current();
}

/** @brief True when a configuration is installed (a .acf was loaded). */
bool AccessSecurity::active() const
{
    return config() != nullptr;
}

Access AccessSecurity::access(const std::string& asg, int level, const std::string& user,
                              const std::string& host) const
{
    std::shared_ptr<const Config> c = config();
    if(!c)
        return ACCESS_RPC;                  // off: everything allowed
    return c->access(asg, level, user, host);
}

} // namespace as
} // namespace paras
