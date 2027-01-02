// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file StreamParse.cpp
 * @brief StreamDevice parser, part 1: the text of a protocol file, down to
 *        quoted strings and formats (%d, %{a|b}, %[set], %\<sum>).
 *
 * Protocols, settings and commands are in StreamProtocol.cpp.
 */
#include "StreamParse.h"

#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <cstring>

namespace paras {
namespace stream {

/* ---- Format classification ---------------------------------------- */

bool Format::isInteger() const
{
    return conversion != 0 && (std::strchr("diuxXobcr", conversion) != 0 || conversion == '{');
}

bool Format::isDouble() const
{
    return conversion != 0 && std::strchr("feEgG", conversion) != 0;
}

bool Format::isString() const
{
    return conversion == 's' || conversion == '[';
}

namespace parse {

namespace {

/** @brief True for white space. */
bool isSpace(char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; }
/** @brief True for a decimal digit. */
bool isDigit(char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; }
/** @brief True for a letter, digit or underscore. */
bool isNameChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; }

} // namespace

/* ---- Lexer ----------------------------------------------------------- */

/** @brief Skip blanks, new lines (counted) and # comments. */
void Lexer::skipSpace()
{
    while(at < s.size())
    {
        const char c = s[at];
        if(c == '\n')
        {
            ++line;
            ++at;
        }
        else if(isSpace(c))
            ++at;
        else if(c == '#')                       // comment to the end of the line
            while(at < s.size() && s[at] != '\n')
                ++at;
        else
            break;
    }
}

/** @brief True at the end of the text (after blanks). */
bool Lexer::end()
{
    skipSpace();
    return at >= s.size();
}

/** @brief The next character after blanks, not consumed (0 at the end). */
char Lexer::peek()
{
    skipSpace();
    return at < s.size() ? s[at] : 0;
}

bool Lexer::accept(char c)
{
    if(peek() != c)
        return false;
    ++at;
    return true;
}

std::string Lexer::word()
{
    skipSpace();
    const std::size_t begin = at;
    if(at < s.size() && s[at] == '@')
        ++at;
    while(at < s.size() && isNameChar(s[at]))
        ++at;
    return s.substr(begin, at - begin);
}

/**
 * @brief A quoted string of a protocol file; an escaped quote does not end it.
 */
bool Lexer::quoted(std::string& out, std::string& error)
{
    skipSpace();
    const char quote = s[at++];
    const std::size_t begin = at;
    while(at < s.size() && s[at] != quote)
    {
        if(s[at] == '\\' && at + 1 < s.size())  // an escaped quote does not end it
            ++at;
        if(s[at] == '\n')
            ++line;
        ++at;
    }
    if(at >= s.size())
    {
        error = "unterminated string";
        return false;
    }
    out = s.substr(begin, at - begin);
    ++at;
    return true;
}

/**
 * @brief A { ... } block up to its matching brace (braces in strings and
 *        comments do not count).
 */
bool Lexer::block(std::string& out, std::string& error)
{
    int depth = 1;
    const std::size_t begin = at;
    while(at < s.size())
    {
        const char c = s[at];
        if(c == '"' || c == '\'')               // braces in strings do not count
        {
            std::string ignored;
            if(!quoted(ignored, error))
                return false;
            continue;
        }
        if(c == '#')                            // nor in comments
        {
            while(at < s.size() && s[at] != '\n')
                ++at;
            continue;
        }
        if(c == '\n')
            ++line;
        if(c == '{')
            ++depth;
        else if(c == '}' && --depth == 0)
        {
            out = s.substr(begin, at - begin);
            ++at;
            return true;
        }
        ++at;
    }
    error = "missing '}'";
    return false;
}

/** @brief One statement up to its ';' (a ';' in a string does not end it). */
bool Lexer::statement(std::string& out, std::string& error)
{
    const std::size_t begin = at;
    while(at < s.size() && s[at] != ';')
    {
        if(s[at] == '"' || s[at] == '\'')       // a ';' in a string does not end it
        {
            std::string ignored;
            if(!quoted(ignored, error))
                return false;
            continue;
        }
        if(s[at] == '{' || s[at] == '}')        // ran into the next block
        {
            error = "missing ';'";
            return false;
        }
        if(s[at] == '\n')
            ++line;
        ++at;
    }
    if(at >= s.size())
    {
        error = "missing ';'";
        return false;
    }
    out = s.substr(begin, at - begin);
    ++at;
    return true;
}

/* ---- Bytes: constants and escapes ---------------------------------- */

namespace {

/** @brief ASCII control names usable in expressions: Terminator = CR LF; */
const struct { const char* name; char byte; } kConstants[] = {
    { "NUL", 0x00 }, { "SOH", 0x01 }, { "STX", 0x02 }, { "ETX", 0x03 }, { "EOT", 0x04 }, { "ENQ", 0x05 },
    { "ACK", 0x06 }, { "BEL", 0x07 }, { "BS", 0x08 },  { "HT", 0x09 },  { "TAB", 0x09 }, { "LF", 0x0A },
    { "NL", 0x0A },  { "VT", 0x0B },  { "FF", 0x0C },  { "NP", 0x0C },  { "CR", 0x0D },  { "SO", 0x0E },
    { "SI", 0x0F },  { "DLE", 0x10 }, { "DC1", 0x11 }, { "XON", 0x11 }, { "DC2", 0x12 }, { "DC3", 0x13 },
    { "XOFF", 0x13 }, { "DC4", 0x14 }, { "NAK", 0x15 }, { "SYN", 0x16 }, { "ETB", 0x17 }, { "CAN", 0x18 },
    { "EM", 0x19 },  { "SUB", 0x1A }, { "ESC", 0x1B }, { "FS", 0x1C },  { "GS", 0x1D },  { "RS", 0x1E },
    { "US", 0x1F },  { "SP", 0x20 },  { "DEL", 0x7F },
};

/**
 * @brief The byte of a named constant (CR, LF, NUL, ESC, ...).
 *
 * @return false for another word
 */
bool constantByte(const std::string& word, char& byte)
{
    for(std::size_t k = 0; k < sizeof kConstants / sizeof kConstants[0]; ++k)
        if(word == kConstants[k].name)
        {
            byte = kConstants[k].byte;
            return true;
        }
    return false;
}

/** @brief The value of a hexadecimal digit. */
int hexDigit(char h)
{
    return isDigit(h) ? h - '0' : std::tolower(static_cast<unsigned char>(h)) - 'a' + 10;
}

} // namespace

/**
 * @brief A StreamDevice escape: \\xHH, \\ooo octal, or the character itself (\\
 *        \" \$ \% ...).
 */
bool escape(const std::string& s, std::size_t& i, std::string& out, std::string& error)
{
    if(i + 1 >= s.size())
    {
        error = "a lone '\\' at the end of a string";
        return false;
    }
    const char c = s[++i];
    switch(c)
    {
    case 'r': out += '\r'; return true;
    case 'n': out += '\n'; return true;
    case 't': out += '\t'; return true;
    case 'e': out += '\x1b'; return true;
    case 'a': out += '\a'; return true;
    case 'b': out += '\b'; return true;
    case 'f': out += '\f'; return true;
    case 'v': out += '\v'; return true;
    case 'x':                                   // \xHH: one or two hex digits
    {
        int value = 0, digits = 0;
        while(digits < 2 && i + 1 < s.size() && std::isxdigit(static_cast<unsigned char>(s[i + 1])))
        {
            value = value * 16 + hexDigit(s[++i]);
            ++digits;
        }
        if(digits == 0)
        {
            error = "'\\x' without hex digits";
            return false;
        }
        out += static_cast<char>(value);
        return true;
    }
    case '0': case '1': case '2': case '3':     // \ooo: up to three octal digits
    {
        int value = c - '0', digits = 1;
        while(digits < 3 && i + 1 < s.size() && s[i + 1] >= '0' && s[i + 1] <= '7')
        {
            value = value * 8 + (s[++i] - '0');
            ++digits;
        }
        out += static_cast<char>(value);
        return true;
    }
    default:                                    // \\ \" \' \$ \% \? ...: the character itself
        out += c;
        return true;
    }
}

/* ---- Formats --------------------------------------------------------- */

namespace {

/**
 * @brief Flags, width and precision: the part of "%-08.3f" between '%' and the
 *        conversion.
 */
void parseFlagsWidthPrecision(const std::string& s, std::size_t& i, Format& f)
{
    for(; i < s.size() && std::strchr("-+ 0#*?", s[i]) != 0; ++i)
    {
        switch(s[i])
        {
        case '-': f.left = true; break;
        case '+': f.plus = true; break;
        case ' ': f.space = true; break;
        case '0': f.zero = true; break;
        case '#': f.alt = true; break;
        case '*': f.skip = true; break;
        case '?': f.optional = true; break;
        }
    }
    if(i < s.size() && isDigit(s[i]))
    {
        f.width = 0;
        while(i < s.size() && isDigit(s[i]))
            f.width = f.width * 10 + (s[i++] - '0');
    }
    if(i < s.size() && s[i] == '.')
    {
        ++i;
        f.precision = 0;
        while(i < s.size() && isDigit(s[i]))
            f.precision = f.precision * 10 + (s[i++] - '0');
    }
}

/**
 * @brief %{off|on} or %{off=0|on=5}: s[i] is '{'.
 *
 * Each choice's value is its index unless it ends in "=number". A backslash
 * escapes '|', '}' or '='.
 */
bool parseEnum(const std::string& s, std::size_t& i, Format& f, std::string& error)
{
    std::string choice;
    for(++i; i < s.size(); ++i)
    {
        const char c = s[i];
        if(c == '\\' && i + 1 < s.size())
        {
            choice += s[++i];
            continue;
        }
        if(c != '|' && c != '}')
        {
            choice += c;
            continue;
        }
        /* One choice complete. */
        long value = static_cast<long>(f.choices.size());
        const std::size_t eq = choice.rfind('=');
        if(eq != std::string::npos && eq + 1 < choice.size())
        {
            char* end = 0;
            const long v = std::strtol(choice.c_str() + eq + 1, &end, 0);
            if(*end == '\0')
            {
                value = v;
                choice.erase(eq);
            }
        }
        f.choices.push_back(choice);
        f.choiceValues.push_back(value);
        choice.clear();
        if(c == '}')
        {
            f.conversion = '{';
            ++i;
            return true;
        }
    }
    error = "an enum format %{...} without '}'";
    return false;
}

/**
 * @brief %\<crc16>: s[i] is '<'.
 *
 * The name must be a checksum we compute.
 */
bool parseChecksum(const std::string& s, std::size_t& i, Format& f, std::string& error)
{
    const std::size_t close = s.find('>', i);
    if(close == std::string::npos)
    {
        error = "a checksum format %<...> without '>'";
        return false;
    }
    f.checksum = s.substr(i + 1, close - i - 1);
    uint32_t unused;
    int bytes;
    if(!checksum(f.checksum, std::string(), unused, bytes))
    {
        error = "unknown checksum '" + f.checksum + "'";
        return false;
    }
    f.conversion = '<';
    i = close + 1;
    return true;
}

/**
 * @brief %[A-Z0-9] or %[^\\r]: s[i] is '['.
 *
 * Ranges are expanded into the set; a ']' right after '[' (or '[^') is a
 * member, not the end.
 */
bool parseCharset(const std::string& s, std::size_t& i, Format& f, std::string& error)
{
    std::size_t k = i + 1;
    if(k < s.size() && s[k] == '^')
    {
        f.charsetNegated = true;
        ++k;
    }
    std::string set;
    for(bool first = true; k < s.size() && (first || s[k] != ']'); ++k, first = false)
    {
        if(s[k] == '\\' && k + 1 < s.size())
        {
            if(!escape(s, k, set, error))
                return false;
            continue;
        }
        if(s[k] == '-' && !set.empty() && k + 1 < s.size() && s[k + 1] != ']')
        {
            /* a-z: add everything after the 'a' already in the set, up to 'z' */
            const unsigned from = static_cast<unsigned char>(set[set.size() - 1]);
            const unsigned to = static_cast<unsigned char>(s[++k]);
            for(unsigned c = from + 1; c <= to; ++c)
                set += static_cast<char>(c);
            continue;
        }
        set += s[k];
    }
    if(k >= s.size())
    {
        error = "a character set %[...] without ']'";
        return false;
    }
    f.charset = set;
    f.conversion = '[';
    i = k + 1;
    return true;
}

/**
 * @brief One format; s[i] is the character after '%'.
 *
 * Leaves i after the format. Refuses what PARAS does not implement, with a
 * message saying so, rather than reading it wrongly.
 */
bool parseFormat(const std::string& s, std::size_t& i, Format& f, std::string& error)
{
    parseFlagsWidthPrecision(s, i, f);
    if(i >= s.size())
    {
        error = "a format without a conversion at the end of the string";
        return false;
    }
    const char c = s[i];
    switch(c)
    {
    case '{': return parseEnum(s, i, f, error);
    case '<': return parseChecksum(s, i, f, error);
    case '[': return parseCharset(s, i, f, error);
    case '(':
        error = "field redirection %(...) is not supported";
        return false;
    case '/': case 'D': case 'R': case 'T': case 'm':
        error = std::string("the %") + c + " conversion is not supported";
        return false;
    }
    if(std::strchr("feEgGdiuxXobcsr", c) == 0)
    {
        error = std::string("unknown conversion %") + c;
        return false;
    }
    f.conversion = c;
    ++i;
    return true;
}

/** @brief Append literal bytes, merging with a literal just before them. */
void addLiteral(std::vector<Item>& items, const std::string& bytes)
{
    if(!items.empty() && !items.back().isFormat)
    {
        items.back().text += bytes;
        return;
    }
    Item it;
    it.text = bytes;
    items.push_back(it);
}

/**
 * @brief A quoted string at text[i] (a quote): literals and, with `formats`,
 *        formats.
 *
 * Leaves i after the closing quote.
 */
bool parseQuoted(const std::string& text, std::size_t& i, bool formats, std::vector<Item>& items,
                 std::string& error)
{
    const char quote = text[i++];
    std::string bytes;
    while(i < text.size())
    {
        const char c = text[i];
        if(c == quote)
        {
            ++i;
            if(!bytes.empty())
                addLiteral(items, bytes);
            return true;
        }
        if(c == '\\')
        {
            if(!escape(text, i, bytes, error))
                return false;
            ++i;
            continue;
        }
        if(formats && c == '%')
        {
            if(i + 1 < text.size() && text[i + 1] == '%')   // %% is a literal '%'
            {
                bytes += '%';
                i += 2;
                continue;
            }
            if(!bytes.empty())
            {
                addLiteral(items, bytes);
                bytes.clear();
            }
            Item it;
            it.isFormat = true;
            ++i;
            if(!parseFormat(text, i, it.format, error))
                return false;
            items.push_back(it);
            continue;
        }
        bytes += c;
        ++i;
    }
    error = "unterminated string";
    return false;
}

} // namespace

/**
 * @brief The argument of out/in: strings, bytes by number (13, 0x0D, 015) or by
 *        name (CR, LF, STX ...), and, when formats is true, %-conversions.
 */
bool parseExpression(const std::string& text, bool formats, std::vector<Item>& items, std::string& error)
{
    std::size_t i = 0;
    while(i < text.size())
    {
        const char c = text[i];
        if(isSpace(c) || c == ',')
        {
            ++i;
        }
        else if(c == '"' || c == '\'')
        {
            if(!parseQuoted(text, i, formats, items, error))
                return false;
        }
        else if(isDigit(c))                     // a byte by number: 13, 0x0D, 015
        {
            char* end = 0;
            const long v = std::strtol(text.c_str() + i, &end, 0);
            if(v < 0 || v > 255)
            {
                error = "a byte value must be 0..255";
                return false;
            }
            addLiteral(items, std::string(1, static_cast<char>(v)));
            i = static_cast<std::size_t>(end - text.c_str());
        }
        else if(std::isalpha(static_cast<unsigned char>(c)))   // a constant: CR, LF, STX ...
        {
            const std::size_t begin = i;
            while(i < text.size() && std::isalnum(static_cast<unsigned char>(text[i])))
                ++i;
            char byte;
            if(!constantByte(text.substr(begin, i - begin), byte))
            {
                error = "unknown constant '" + text.substr(begin, i - begin) + "'";
                return false;
            }
            addLiteral(items, std::string(1, byte));
        }
        else
        {
            error = std::string("unexpected '") + c + "'";
            return false;
        }
    }
    return true;
}

/* ---- Small helpers ---------------------------------------------------- */

bool parseInt(const std::string& text, int& out)
{
    const std::string t = trim(text);
    char* end = 0;
    errno = 0;
    const long v = std::strtol(t.c_str(), &end, 0);
    if(t.empty() || *end != '\0' || errno != 0 || v < 0 || v > 1000000000)
        return false;
    out = static_cast<int>(v);
    return true;
}

std::string trim(const std::string& s)
{
    std::size_t begin = 0, end = s.size();
    while(begin < end && isSpace(s[begin]))
        ++begin;
    while(end > begin && isSpace(s[end - 1]))
        --end;
    return s.substr(begin, end - begin);
}

} // namespace parse
} // namespace stream
} // namespace paras
