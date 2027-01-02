// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file StreamFormat.cpp
 * @brief StreamDevice formats at run time: a record's value to device text
 *        (formatValue, buildMessage) and device text back to a value
 *        (scanValue, matchMessage).
 */
#include "StreamProtocol.h"

#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace paras {
namespace stream {

namespace {

/* ---- Output helpers ------------------------------------------------- */

/** @brief A printf conversion with the format's flags, width and precision. */
std::string printfSpec(const Format& f, const char* length, char conversion)
{
    std::string spec = "%";
    if(f.left) spec += '-';
    if(f.plus) spec += '+';
    if(f.space) spec += ' ';
    if(f.zero) spec += '0';
    if(f.alt) spec += '#';
    if(f.width >= 0) spec += std::to_string(f.width);
    if(f.precision >= 0) spec += "." + std::to_string(f.precision);
    spec += length;
    spec += conversion;
    return spec;
}

/**
 * @brief Pad to the format's width, on the right with '-', else on the left.
 */
std::string pad(const Format& f, const std::string& s, char fill = ' ')
{
    if(f.width < 0 || static_cast<int>(s.size()) >= f.width)
        return s;
    const std::string padding(static_cast<std::size_t>(f.width) - s.size(), fill);
    return f.left ? s + padding : padding + s;
}

/** @brief `u` in binary digits. */
std::string binaryDigits(unsigned long long u)
{
    std::string bits;
    do
    {
        bits.insert(bits.begin(), static_cast<char>('0' + (u & 1)));
        u >>= 1;
    } while(u != 0);
    return bits;
}

/**
 * @brief %r: `width` bytes (default 1, at most 8), big endian; '#' little
 *        endian.
 */
bool rawBytes(const Format& f, long long value, std::string& out, std::string& error)
{
    const int n = f.width > 0 ? f.width : 1;
    if(n > 8)
    {
        error = "%r is limited to 8 bytes";
        return false;
    }
    out.clear();
    for(int k = 0; k < n; ++k)
    {
        const int shift = f.alt ? 8 * k : 8 * (n - 1 - k);
        out += static_cast<char>((static_cast<unsigned long long>(value) >> shift) & 0xFF);
    }
    return true;
}

/**
 * @brief The text a checksum adds: binary bytes (high first; '-' low first), or
 *        hex digits with the '0' flag.
 */
std::string checksumText(const Format& f, uint32_t sum, int bytes)
{
    if(f.zero)
    {
        char b[16];
        std::snprintf(b, sizeof b, "%0*X", bytes * 2, sum);
        return b;
    }
    std::string out;
    for(int k = bytes - 1; k >= 0; --k)
        out += static_cast<char>((sum >> (8 * (f.left ? bytes - 1 - k : k))) & 0xFF);
    return out;
}

} // namespace

/* ---- Output --------------------------------------------------------- */

bool formatValue(const Format& f, const Value& v, std::string& out, std::string& error)
{
    char buf[512];
    switch(f.conversion)
    {
    case 'd': case 'i':
        std::snprintf(buf, sizeof buf, printfSpec(f, "ll", 'd').c_str(), v.integer);
        out = buf;
        return true;
    case 'u': case 'x': case 'X': case 'o':
        std::snprintf(buf, sizeof buf, printfSpec(f, "ll", f.conversion).c_str(),
                      static_cast<unsigned long long>(v.integer));
        out = buf;
        return true;
    case 'f': case 'e': case 'E': case 'g': case 'G':
        std::snprintf(buf, sizeof buf, printfSpec(f, "", f.conversion).c_str(), v.number);
        out = buf;
        return true;
    case 'b':
        out = pad(f, binaryDigits(static_cast<unsigned long long>(v.integer)), f.zero && !f.left ? '0' : ' ');
        return true;
    case 'c':
        out = pad(f, std::string(1, v.isText && !v.text.empty() ? v.text[0] : static_cast<char>(v.integer)));
        return true;
    case 's':
    {
        std::string text = v.text;
        if(!v.isText)                           // a number printed as a string
        {
            std::snprintf(buf, sizeof buf, "%.15g", v.number);
            text = buf;
        }
        if(f.precision >= 0 && static_cast<int>(text.size()) > f.precision)
            text.resize(static_cast<std::size_t>(f.precision));
        out = pad(f, text);
        return true;
    }
    case 'r':
        return rawBytes(f, v.integer, out, error);
    case '{':                                   // the choice whose value it is
        for(std::size_t k = 0; k < f.choices.size(); ++k)
            if(f.choiceValues[k] == v.integer)
            {
                out = f.choices[k];
                return true;
            }
        error = "value " + std::to_string(v.integer) + " has no choice in %{...}";
        return false;
    case '[':
        error = "%[...] is for input only";
        return false;
    }
    error = std::string("cannot output %") + f.conversion;
    return false;
}

/**
 * @brief An out message: literal text and the value formatted by each
 *        conversion; %< adds a checksum over what comes before it.
 */
bool buildMessage(const std::vector<Item>& items, const Value& value, std::string& out, std::string& error)
{
    out.clear();
    for(std::size_t k = 0; k < items.size(); ++k)
    {
        const Item& it = items[k];
        if(!it.isFormat)
        {
            out += it.text;
        }
        else if(it.format.conversion == '<')    // over everything before it
        {
            uint32_t sum;
            int bytes;
            checksum(it.format.checksum, out, sum, bytes);
            out += checksumText(it.format, sum, bytes);
        }
        else
        {
            std::string text;
            if(!formatValue(it.format, value, text, error))
                return false;
            out += text;
        }
    }
    return true;
}

/* ---- Input ---------------------------------------------------------- */

namespace {

/* Each scanner reads one conversion from `field` (the input from the
 * current position, cut to the format's width) into `got`, setting `used`
 * to the characters taken. False with a message when the input does not
 * fit; `at` is the input from the current position, for that message. */

/**
 * @brief Read an integer conversion (%d %i %u %o %x %b) from `field`, checking
 *        the sign and the digits for its base.
 *
 * @return false with `error` when the text does not match
 */
bool scanInteger(const Format& f, const std::string& field, const std::string& at, Value& got, std::size_t& used,
                 std::string& error)
{
    const char c = f.conversion;
    const int base = c == 'i' ? 0 : c == 'o' ? 8 : c == 'b' ? 2 : (c == 'x' || c == 'X') ? 16 : 10;
    const char* s = field.c_str();
    const bool sign = s[0] == '-' || s[0] == '+';
    const unsigned char first = static_cast<unsigned char>(s[sign ? 1 : 0]);
    if(!(std::isdigit(first) || (base == 16 && std::isxdigit(first))))
    {
        error = std::string("a number (%") + c + ") expected at '" + printable(at.substr(0, 10)) + "'";
        return false;
    }
    if(c != 'd' && c != 'i' && s[0] == '-')
    {
        error = "an unsigned number expected, not '-'";
        return false;
    }
    char* end = 0;
    errno = 0;
    const long long x = std::strtoll(s, &end, base);
    if(errno == ERANGE)
    {
        error = "number out of range";
        return false;
    }
    used = static_cast<std::size_t>(end - s);
    got.integer = x;
    got.number = static_cast<double>(x);
    return true;
}

/** @brief Read a number for a %f/%e/%g conversion. */
bool scanDouble(const Format& f, const std::string& field, const std::string& at, Value& got, std::size_t& used,
                std::string& error)
{
    const char* s = field.c_str();
    char* end = 0;
    const double x = std::strtod(s, &end);
    if(end == s)
    {
        error = std::string("a number (%") + f.conversion + ") expected at '" + printable(at.substr(0, 10)) + "'";
        return false;
    }
    used = static_cast<std::size_t>(end - s);
    got.number = x;
    got.integer = static_cast<long long>(x);
    return true;
}

/** @brief %s: up to the next space or tab. */
bool scanWord(const std::string& field, Value& got, std::size_t& used, std::string& error)
{
    while(used < field.size() && field[used] != ' ' && field[used] != '\t')
        ++used;
    if(used == 0)
    {
        error = "a string (%s) expected";
        return false;
    }
    got.text = field.substr(0, used);
    got.isText = true;
    return true;
}

/** @brief %c: exactly `width` characters (default 1), spaces included. */
bool scanChars(const Format& f, const std::string& field, Value& got, std::size_t& used, std::string& error)
{
    const std::size_t n = f.width > 0 ? static_cast<std::size_t>(f.width) : 1;
    if(field.size() < n)
    {
        error = "not enough characters for %c";
        return false;
    }
    used = n;
    got.text = field.substr(0, n);
    got.isText = true;
    got.integer = static_cast<unsigned char>(field[0]);
    got.number = static_cast<double>(got.integer);
    return true;
}

/** @brief %r: `width` bytes, big endian ('#': little endian). */
bool scanRaw(const Format& f, const std::string& field, Value& got, std::size_t& used, std::string& error)
{
    const std::size_t n = f.width > 0 ? static_cast<std::size_t>(f.width) : 1;
    if(n > 8)
    {
        error = "%r is limited to 8 bytes";
        return false;
    }
    if(field.size() < n)
    {
        error = "not enough bytes for %r";
        return false;
    }
    unsigned long long x = 0;
    for(std::size_t k = 0; k < n; ++k)
        x = (x << 8) | static_cast<unsigned char>(field[f.alt ? n - 1 - k : k]);
    used = n;
    got.integer = static_cast<long long>(x);
    got.number = static_cast<double>(x);
    return true;
}

/**
 * @brief %[set]: as many characters of the set (or, with '^', not in it) as
 *        there are.
 */
bool scanCharset(const Format& f, const std::string& field, const std::string& at, Value& got, std::size_t& used,
                 std::string& error)
{
    while(used < field.size() && (f.charset.find(field[used]) != std::string::npos) != f.charsetNegated)
        ++used;
    if(used == 0)
    {
        error = "no character of %[" + std::string(f.charsetNegated ? "^" : "") + printable(f.charset) +
                "] at '" + printable(at.substr(0, 10)) + "'";
        return false;
    }
    got.text = field.substr(0, used);
    got.isText = true;
    return true;
}

/**
 * @brief %{a|b}: the longest choice the input starts with ("ON" before "O").
 */
bool scanEnum(const Format& f, const std::string& at, Value& got, std::size_t& used, std::string& error)
{
    std::size_t best = std::string::npos;
    for(std::size_t k = 0; k < f.choices.size(); ++k)
    {
        const std::string& choice = f.choices[k];
        if(at.compare(0, choice.size(), choice) == 0 && (best == std::string::npos || choice.size() > used))
        {
            best = k;
            used = choice.size();
        }
    }
    if(best == std::string::npos)
    {
        error = "none of the choices of %{...} at '" + printable(at.substr(0, 10)) + "'";
        return false;
    }
    got.integer = f.choiceValues[best];
    got.number = static_cast<double>(got.integer);
    got.text = f.choices[best];
    return true;
}

} // namespace

/**
 * @brief Read one conversion from the input, as scanf does: numbers and words
 *        may follow spaces; %c, %r, %[ and %{ take the input exactly.
 *
 * With '?' the field may be absent (value 0 or empty).
 */
bool scanValue(const Format& f, const std::string& in, std::size_t& pos, Value& v, std::string& error)
{
    /* Numbers and words may follow spaces, as in scanf; %c, %r, %[ and
     * %{ take the input exactly as it is. */
    std::size_t p = pos;
    if(std::strchr("diuxXofeEgGsb", f.conversion) != 0)
        while(p < in.size() && (in[p] == ' ' || in[p] == '\t'))
            ++p;
    const std::string at = in.substr(p);
    const std::string field = f.width > 0 ? at.substr(0, static_cast<std::size_t>(f.width)) : at;

    Value got;
    std::size_t used = 0;
    bool ok;
    switch(f.conversion)
    {
    case 'd': case 'i': case 'u': case 'x': case 'X': case 'o': case 'b':
        ok = scanInteger(f, field, at, got, used, error);
        break;
    case 'f': case 'e': case 'E': case 'g': case 'G':
        ok = scanDouble(f, field, at, got, used, error);
        break;
    case 's':
        ok = scanWord(field, got, used, error);
        break;
    case 'c':
        ok = scanChars(f, field, got, used, error);
        break;
    case 'r':
        if(f.width > 8)
        {
            error = "%r is limited to 8 bytes";
            return false;                       // a protocol error, '?' does not excuse it
        }
        ok = scanRaw(f, field, got, used, error);
        break;
    case '[':
        ok = scanCharset(f, field, at, got, used, error);
        break;
    case '{':
        ok = scanEnum(f, at, got, used, error);
        break;
    default:
        error = std::string("cannot input %") + f.conversion;
        return false;
    }
    if(ok && used == 0 && f.conversion != '{')
    {
        error = "nothing matched %" + std::string(1, f.conversion);
        ok = false;
    }

    if(!ok)
    {
        /* '?': the field may be absent; the value is then 0 / empty and the
         * input stays where it was. */
        if(!f.optional)
            return false;
        error.clear();
        if(!f.skip)
            v = Value();
        return true;
    }
    pos = p + used;
    if(!f.skip)
        v = got;
    return true;
}

/**
 * @brief Match an in message: literal text exactly, each conversion read, a
 *        checksum checked.
 *
 * Extra input is an error when extraInputError.
 */
bool matchMessage(const std::vector<Item>& items, const std::string& input, bool extraInputError,
                  Value& value, bool& stored, std::string& error)
{
    std::size_t pos = 0;
    stored = false;
    for(std::size_t k = 0; k < items.size(); ++k)
    {
        const Item& it = items[k];
        if(!it.isFormat)                        // literal text must be there exactly
        {
            if(input.compare(pos, it.text.size(), it.text) != 0)
            {
                error = "input '" + printable(input) + "' does not match '" + printable(it.text) +
                        "' at position " + std::to_string(pos);
                return false;
            }
            pos += it.text.size();
            continue;
        }
        if(it.format.conversion == '<')         // checksum over the input before it
        {
            uint32_t sum;
            int bytes;
            checksum(it.format.checksum, input.substr(0, pos), sum, bytes);
            const std::string want = checksumText(it.format, sum, bytes);
            if(input.compare(pos, want.size(), want) != 0)
            {
                error = "checksum " + it.format.checksum + " mismatch: expected '" + printable(want) + "'";
                return false;
            }
            pos += want.size();
            continue;
        }
        Value v;
        if(!scanValue(it.format, input, pos, v, error))
        {
            error = "input '" + printable(input) + "': " + error;
            return false;
        }
        if(!it.format.skip)
        {
            value = v;
            stored = true;
        }
    }
    if(pos < input.size() && extraInputError)
    {
        error = "extra input '" + printable(input.substr(pos)) + "' after the match";
        return false;
    }
    return true;
}

/* ---- Messages ----------------------------------------------------- */

std::string printable(const std::string& bytes)
{
    std::string out;
    for(std::size_t k = 0; k < bytes.size(); ++k)
    {
        const unsigned char c = static_cast<unsigned char>(bytes[k]);
        if(c == '\r') out += "\\r";
        else if(c == '\n') out += "\\n";
        else if(c == '\t') out += "\\t";
        else if(c == '\\') out += "\\\\";
        else if(c < 0x20 || c >= 0x7F)
        {
            char b[8];
            std::snprintf(b, sizeof b, "\\x%02X", c);
            out += b;
        }
        else out += static_cast<char>(c);
    }
    return out;
}

} // namespace stream
} // namespace paras
