// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file StreamProtocol.cpp
 * @brief StreamDevice parser, part 2: protocol files, settings, variables,
 *        arguments and commands.
 *
 * Strings and formats are in StreamParse.cpp.
 *
 * A file is read once (ProtocolFile::parse). Each protocol is kept as text
 * with the global settings that precede it; build() substitutes the
 * record's arguments and variables and only then parses the commands, as
 * StreamDevice does, so "$1" may stand for any part of a command.
 */
#include "StreamParse.h"

#include <cctype>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace paras {
namespace stream {

using parse::Lexer;
using parse::parseExpression;
using parse::parseInt;
using parse::trim;

namespace {

/** @brief `message` prefixed with "line N: ". */
std::string atLine(int line, const std::string& message)
{
    return "line " + std::to_string(line) + ": " + message;
}

/* ---- Settings ------------------------------------------------------- */

const char* const kSettingNames[] = { "Terminator", "InTerminator", "OutTerminator", "Separator", "ReplyTimeout",
                                      "ReadTimeout", "WriteTimeout", "LockTimeout", "PollPeriod", "MaxInput",
                                      "ExtraInput" };

/** @brief True for a setting name (Terminator, ReplyTimeout, ...). */
bool isSettingName(const std::string& name)
{
    for(std::size_t k = 0; k < sizeof kSettingNames / sizeof kSettingNames[0]; ++k)
        if(name == kSettingNames[k])
            return true;
    return false;
}

/** @brief The bytes of a terminator-like value: CR LF, "\\r\\n", 0x0D ... */
bool parseBytes(const std::string& value, std::string& out, std::string& error)
{
    std::vector<Item> items;
    if(!parseExpression(value, false, items, error))
        return false;
    out = items.empty() ? std::string() : items[0].text;
    return true;
}

/**
 * @brief A setting that takes milliseconds.
 *
 * @return false with `error` when `value` is not a number
 */
bool parseMilliseconds(const std::string& name, const std::string& value, int& out, std::string& error)
{
    if(parseInt(value, out))
        return true;
    error = name + " needs a number of milliseconds";
    return false;
}

/**
 * @brief "Name = value" into `s`.
 *
 * The caller has checked isSettingName().
 */
bool applySetting(const std::string& name, const std::string& value, Settings& s, std::string& error)
{
    if(name == "Terminator")
    {
        if(!parseBytes(value, s.inTerminator, error))
            return false;
        s.outTerminator = s.inTerminator;
        s.inTerminatorSet = s.outTerminatorSet = true;
        return true;
    }
    if(name == "InTerminator")
    {
        s.inTerminatorSet = true;
        return parseBytes(value, s.inTerminator, error);
    }
    if(name == "OutTerminator")
    {
        s.outTerminatorSet = true;
        return parseBytes(value, s.outTerminator, error);
    }
    if(name == "Separator")                     // for arrays, which PARAS does not have: kept, unused
        return parseBytes(value, s.separator, error);
    if(name == "ExtraInput")
    {
        const std::string v = trim(value);
        if(v != "Error" && v != "Ignore")
        {
            error = "ExtraInput must be Error or Ignore";
            return false;
        }
        s.extraInputError = v == "Error";
        return true;
    }
    int* ms = name == "ReplyTimeout" ? &s.replyTimeoutMs
            : name == "ReadTimeout"  ? &s.readTimeoutMs
            : name == "WriteTimeout" ? &s.writeTimeoutMs
            : name == "LockTimeout"  ? &s.lockTimeoutMs
            : name == "PollPeriod"   ? &s.pollPeriodMs
            : &s.maxInput;              // MaxInput (a byte count)
    return parseMilliseconds(name, value, *ms, error);
}

/**
 * @brief "Name = value;" statements only: the global settings collected before
 *        a protocol.
 */
bool parseSettings(const std::string& text, Settings& settings, std::string& error)
{
    Lexer lx(text);
    while(!lx.end())
    {
        const std::string name = lx.word();
        std::string value;
        if(name.empty() || !lx.accept('='))
        {
            error = "a setting 'Name = value;' expected";
            return false;
        }
        if(!lx.statement(value, error) || !applySetting(name, value, settings, error))
            return false;
    }
    return true;
}

/* ---- Commands ------------------------------------------------------- */

bool parseBody(const std::string& text, Protocol& p, std::vector<Command>& into, bool topLevel, std::string& error);

/** @brief \@init { ... } and the other handlers; `name` includes the '@'. */
bool parseHandler(Lexer& lx, const std::string& name, Protocol& p, std::string& error)
{
    std::vector<Command>* handler = name == "@init"         ? &p.onInit
                                  : name == "@mismatch"     ? &p.onMismatch
                                  : name == "@replytimeout" ? &p.onReplyTimeout
                                  : name == "@readtimeout"  ? &p.onReadTimeout
                                  : name == "@writetimeout" ? &p.onWriteTimeout
                                  : 0;
    if(handler == 0)
    {
        error = "unknown handler " + name;
        return false;
    }
    std::string body;
    if(!lx.accept('{'))
    {
        error = "'{' expected after " + name;
        return false;
    }
    if(!lx.block(body, error))
        return false;
    if(!parseBody(body, p, *handler, false, error))
    {
        error = name + ": " + error;
        return false;
    }
    return true;
}

/** @brief A command `word` whose argument text (up to ';') is `rest`. */
bool parseCommand(const std::string& word, const std::string& rest, Command& c, std::string& error)
{
    if(word == "out" || word == "in")
    {
        c.op = word == "out" ? Command::Out : Command::In;
        if(!parseExpression(rest, true, c.items, error))
        {
            error = word + ": " + error;
            return false;
        }
        if(c.op == Command::Out)
            for(std::size_t k = 0; k < c.items.size(); ++k)
            {
                const Item& it = c.items[k];
                if(it.isFormat && (it.format.skip || it.format.optional || it.format.conversion == '['))
                {
                    error = "out: %[...] and the * and ? flags are for input only";
                    return false;
                }
            }
        return true;
    }
    if(word == "wait" || word == "event" || word == "connect")
    {
        /* event: no hardware events in PARAS, so it waits like "wait". */
        c.op = word == "wait" ? Command::Wait : word == "event" ? Command::Event : Command::Connect;
        if(!parseInt(rest, c.milliseconds))
        {
            error = word + " needs a time in milliseconds";
            return false;
        }
        return true;
    }
    if(word == "disconnect")
    {
        c.op = Command::Disconnect;
        if(!trim(rest).empty())
        {
            error = "disconnect takes no argument";
            return false;
        }
        return true;
    }
    error = word == "exec" ? "exec is not supported" : "unknown command '" + word + "'";
    return false;
}

/**
 * @brief The statements of a protocol (or of a handler, topLevel false):
 *        commands into `into`, local settings into p.settings, handlers into
 *        p's lists.
 */
bool parseBody(const std::string& text, Protocol& p, std::vector<Command>& into, bool topLevel, std::string& error)
{
    Lexer lx(text);
    while(!lx.end())
    {
        const int line = lx.line;
        const std::string word = lx.word();
        std::string message;

        if(word.empty())
        {
            error = atLine(line, std::string("unexpected '") + lx.peek() + "'");
            return false;
        }

        if(word[0] == '@')                      // a handler
        {
            if(!topLevel)
            {
                error = atLine(line, "a handler inside a handler");
                return false;
            }
            if(!parseHandler(lx, word, p, message))
            {
                error = atLine(line, message);
                return false;
            }
            continue;
        }

        if(lx.accept('='))                      // a setting for this protocol only
        {
            std::string value;
            if(!lx.statement(value, message))
            {
                error = atLine(line, message);
                return false;
            }
            if(!isSettingName(word))
            {
                error = atLine(line, "unknown setting '" + word + "'");
                return false;
            }
            if(!applySetting(word, value, p.settings, message))
            {
                error = atLine(line, message);
                return false;
            }
            continue;
        }

        /* A command. "event(n) ms;": the event number is ignored. */
        if(word == "event" && lx.accept('('))
        {
            while(lx.at < text.size() && text[lx.at] != ')')
                ++lx.at;
            if(!lx.accept(')'))
            {
                error = atLine(line, "')' expected after event(");
                return false;
            }
        }
        std::string rest;
        Command c;
        if(!lx.statement(rest, message) || !parseCommand(word, rest, c, message))
        {
            error = atLine(line, message);
            return false;
        }
        into.push_back(c);
    }
    return true;
}

/* ---- Arguments and variables ----------------------------------------- */

/**
 * @brief Replace $1..$9 (the record's arguments) and $name / ${name} (variables
 *        of the file) anywhere in the text, inside strings too, as StreamDevice
 *        does.
 *
 * Inside quotes StreamDevice writes the arguments \$1..\$9 (its manual: "$1 ...
 * $9 outside quotes or \$1 ... \$9 within quotes"), so "\$" plus a digit 1-9 is
 * an argument as well, e.g. out "AD \$1". Any other "\$" stays as it is (the
 * string parser turns it into a '$').
 */
bool substitute(const std::string& text, const std::vector<std::string>& args,
                const std::map<std::string, std::string>& variables, std::string& out, std::string& error)
{
    out.clear();
    for(std::size_t i = 0; i < text.size(); ++i)
    {
        const char c = text[i];
        if(c == '\\' && i + 2 < text.size() && text[i + 1] == '$' &&
           text[i + 2] >= '1' && text[i + 2] <= '9')   // \$1 .. \$9: an argument
        {
            const std::size_t k = static_cast<std::size_t>(text[i + 2] - '1');
            if(k >= args.size())
            {
                error = std::string("\\$") + text[i + 2] + " used but only " + std::to_string(args.size()) +
                        " argument(s) given";
                return false;
            }
            out += args[k];
            i += 2;
            continue;
        }
        if(c == '\\' && i + 1 < text.size())    // keep escapes for the string parser
        {
            out += c;
            out += text[++i];
            continue;
        }
        if(c != '$' || i + 1 >= text.size())
        {
            out += c;
            continue;
        }

        const char next = text[i + 1];
        if(next >= '1' && next <= '9')          // $1 .. $9
        {
            const std::size_t k = static_cast<std::size_t>(next - '1');
            if(k >= args.size())
            {
                error = std::string("$") + next + " used but only " + std::to_string(args.size()) +
                        " argument(s) given";
                return false;
            }
            out += args[k];
            ++i;
            continue;
        }

        std::string name;                       // ${name} or $name
        std::size_t after = i + 1;
        if(next == '{')
        {
            const std::size_t close = text.find('}', after);
            if(close == std::string::npos)
            {
                error = "'${' without '}'";
                return false;
            }
            name = text.substr(after + 1, close - after - 1);
            after = close + 1;
        }
        else
        {
            while(after < text.size() && (std::isalnum(static_cast<unsigned char>(text[after])) || text[after] == '_'))
                ++after;
            name = text.substr(i + 1, after - i - 1);
        }
        const std::map<std::string, std::string>::const_iterator v = variables.find(name);
        if(name.empty() || v == variables.end())
        {
            error = "unknown variable $" + name;
            return false;
        }
        out += v->second;
        i = after - 1;
    }
    return true;
}

/** @brief A variable's value without surrounding quotes: MAXI = "100"; */
std::string unquote(const std::string& value)
{
    std::string v = trim(value);
    if(v.size() >= 2 && (v[0] == '"' || v[0] == '\'') && v[v.size() - 1] == v[0])
        v = v.substr(1, v.size() - 2);
    return v;
}

} // namespace

/* ---- ProtocolFile ----------------------------------------------------- */

/**
 * @brief Top level of a file: "Name = value;" (a setting if Name is one, else a
 *        variable) and "name { ... }" (a protocol).
 *
 * A protocol remembers the global settings that came before it.
 */
bool ProtocolFile::parse(const std::string& text, std::string& error)
{
    protocols_.clear();
    variables_.clear();
    Lexer lx(text);
    std::string settings;               // global settings so far, as text
    while(!lx.end())
    {
        const int line = lx.line;
        const std::string name = lx.word();
        if(name.empty() || name[0] == '@')
        {
            error = atLine(line, "a protocol name or a setting expected");
            return false;
        }

        if(lx.accept('='))
        {
            std::string value;
            if(!lx.statement(value, error))
            {
                error = atLine(line, error);
                return false;
            }
            if(isSettingName(name))
                settings += name + " = " + value + ";\n";
            else
                variables_[name] = unquote(value);
            continue;
        }

        if(!lx.accept('{'))
        {
            error = atLine(line, "'{' or '=' expected after '" + name + "'");
            return false;
        }
        Entry e;
        e.line = line;
        e.settings = settings;
        if(!lx.block(e.body, error))
        {
            error = atLine(line, "protocol " + name + ": " + error);
            return false;
        }
        if(protocols_.count(name) != 0)
        {
            error = atLine(line, "protocol " + name + " defined twice");
            return false;
        }
        protocols_[name] = e;
    }

    /* Report a bad global setting now, even if no record uses it. */
    Settings check;
    return parseSettings(settings, check, error);
}

/** @brief Read and parse a StreamDevice protocol file. */
bool ProtocolFile::load(const std::string& path, std::string& error)
{
    std::ifstream in(path.c_str(), std::ios::binary);
    if(!in)
    {
        error = "cannot read " + path;
        return false;
    }
    std::stringstream text;
    text << in.rdbuf();
    if(!parse(text.str(), error))
    {
        error = path + ": " + error;
        return false;
    }
    return true;
}

/**
 * @brief Settings first (global, then the protocol's own), then the commands
 *        with $1..$9 and variables substituted.
 */
bool ProtocolFile::build(const std::string& name, const std::vector<std::string>& args, Protocol& out,
                         std::string& error) const
{
    const std::map<std::string, Entry>::const_iterator it = protocols_.find(name);
    if(it == protocols_.end())
    {
        error = "no protocol '" + name + "'";
        return false;
    }
    const Entry& e = it->second;
    out = Protocol();
    out.name = name;
    std::string body, message;
    if(!parseSettings(e.settings, out.settings, error))
        return false;
    if(!substitute(e.body, args, variables_, body, message))
    {
        error = "protocol " + name + ": " + message;
        return false;
    }
    if(!parseBody(body, out, out.body, true, message))
    {
        error = "protocol " + name + " (line " + std::to_string(e.line) + "): " + message;
        return false;
    }
    if(out.body.empty())
    {
        error = "protocol " + name + " has no commands";
        return false;
    }
    return true;
}

/** @brief The protocol names in the file. */
std::vector<std::string> ProtocolFile::names() const
{
    std::vector<std::string> names;
    for(std::map<std::string, Entry>::const_iterator it = protocols_.begin(); it != protocols_.end(); ++it)
        names.push_back(it->first);
    return names;
}

/* ---- Finding files -------------------------------------------------- */

namespace {

/** @brief True when `path` can be opened. */
bool fileExists(const std::string& path)
{
    std::ifstream f(path.c_str());
    return static_cast<bool>(f);
}

} // namespace

/**
 * @brief The name as given if it exists (or is absolute), else the first
 *        directory of STREAM_PROTOCOL_PATH (':' separated, default ".") that
 *        has it.
 *
 * Empty if not found.
 */
std::string findProtocolFile(const std::string& name)
{
    if(name.empty())
        return std::string();
    if(name[0] == '/' || fileExists(name))
        return fileExists(name) ? name : std::string();
    const char* env = std::getenv("STREAM_PROTOCOL_PATH");
    const std::string path = env != 0 ? env : ".";
    for(std::size_t begin = 0; begin <= path.size();)
    {
        std::size_t end = path.find(':', begin);
        if(end == std::string::npos)
            end = path.size();
        const std::string dir = end > begin ? path.substr(begin, end - begin) : std::string(".");
        if(fileExists(dir + "/" + name))
            return dir + "/" + name;
        begin = end + 1;
    }
    return std::string();
}

} // namespace stream
} // namespace paras
