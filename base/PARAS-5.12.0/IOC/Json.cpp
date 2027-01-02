// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file Json.cpp
 * @brief A small JSON parser (no library, works on every RTOS): recursive
 *        descent over the text, building a JsonValue tree.
 *
 * Used for info(Q:group, ...), the sequencer's files and the archiver's
 * configuration.
 */
#include "Json.h"

#include <cctype>
#include <cstdio>
#include <cstdlib>

namespace paras {

namespace {

/**
 * @brief Reads JSON (and the relaxed form EPICS accepts in info() values:
 *        comments, single quotes, bare words).
 */
class Reader
{
public:
    /** @brief A reader of `t`. */
    explicit Reader(const std::string& t) : s_(t), p_(0), error_() {}

    /**
     * @brief Read one value and check that nothing but blanks follows.
     *
     * @return false with `error` set (what and where)
     */
    bool document(JsonValue& out, std::string& error)
    {
        const bool ok = value(out);
        skip();
        if(ok && p_ < s_.size())
            fail("text after the JSON value");
        error = error_;
        return error_.empty();
    }

private:
    const std::string& s_;
    std::size_t p_;
    std::string error_;

    /** @brief Record the first error with its position (1-based). */
    void fail(const std::string& why)
    {
        if(!error_.empty())
            return;
        char where[32];
        std::snprintf(where, sizeof where, " at character %u", static_cast<unsigned>(p_ + 1));
        error_ = why + where;
    }

    /** @brief Skip blanks and // or / * * / comments. */
    void skip()
    {
        while(p_ < s_.size())
        {
            if(std::isspace(static_cast<unsigned char>(s_[p_])))
                ++p_;
            else if(s_.compare(p_, 2, "//") == 0)
                while(p_ < s_.size() && s_[p_] != '\n') ++p_;
            else if(s_[p_] == '#')
                while(p_ < s_.size() && s_[p_] != '\n') ++p_;
            else
                break;
        }
    }

    /**
     * @brief In a key, ':' ends the word (it separates key and value); a key
     *        containing ':' must be quoted, as in QSRV ("LLRF:CAV1").
     */
    static bool wordChar(char c, bool inKey)
    {
        return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '+' || c == '-' ||
               c == '.' || c == '*' || (c == ':' && !inKey);
    }

    /** @brief A quoted string (" or '), with escapes. */
    bool string(std::string& out)
    {
        out.clear();
        const char quote = s_[p_++];
        while(p_ < s_.size() && s_[p_] != quote)
        {
            char c = s_[p_++];
            if(c == '\\' && p_ < s_.size())
            {
                c = s_[p_++];
                if(c == 'n') c = '\n';
                else if(c == 't') c = '\t';
            }
            out += c;
        }
        if(p_ >= s_.size())
        {
            fail("unterminated string");
            return false;
        }
        ++p_;
        return true;
    }

    bool word(std::string& out, bool inKey = false)
    {
        const std::size_t start = p_;
        while(p_ < s_.size() && wordChar(s_[p_], inKey))
            ++p_;
        out = s_.substr(start, p_ - start);
        if(out.empty())
        {
            fail(std::string("unexpected '") + (p_ < s_.size() ? s_[p_] : ' ') + "'");
            return false;
        }
        return true;
    }

    /** @brief An object key: a quoted string or a bare word. */
    bool key(std::string& out)
    {
        skip();
        if(p_ < s_.size() && (s_[p_] == '"' || s_[p_] == '\''))
            return string(out);
        return word(out, true);
    }

    /**
     * @brief Any value: object, array, string, number, true, false, null or a
     *        bare word.
     */
    bool value(JsonValue& v)
    {
        skip();
        if(p_ >= s_.size())
        {
            fail("missing value");
            return false;
        }
        const char c = s_[p_];
        if(c == '{')
        {
            v.type = JsonValue::OBJECT;
            ++p_;
            skip();
            if(p_ < s_.size() && s_[p_] == '}') { ++p_; return true; }
            for(;;)
            {
                std::string k;
                if(!key(k)) return false;
                skip();
                if(p_ >= s_.size() || s_[p_] != ':') { fail("expected ':'"); return false; }
                ++p_;
                JsonValue member;
                if(!value(member)) return false;
                v.members.push_back(std::make_pair(k, member));
                skip();
                if(p_ < s_.size() && s_[p_] == ',') { ++p_; skip(); if(p_ < s_.size() && s_[p_] == '}') { ++p_; return true; } continue; }
                if(p_ < s_.size() && s_[p_] == '}') { ++p_; return true; }
                fail("expected ',' or '}'");
                return false;
            }
        }
        if(c == '[')
        {
            v.type = JsonValue::ARRAY;
            ++p_;
            skip();
            if(p_ < s_.size() && s_[p_] == ']') { ++p_; return true; }
            for(;;)
            {
                JsonValue item;
                if(!value(item)) return false;
                v.items.push_back(item);
                skip();
                if(p_ < s_.size() && s_[p_] == ',') { ++p_; continue; }
                if(p_ < s_.size() && s_[p_] == ']') { ++p_; return true; }
                fail("expected ',' or ']'");
                return false;
            }
        }
        if(c == '"' || c == '\'')
        {
            v.type = JsonValue::STRING;
            return string(v.text);
        }
        std::string w;
        if(!word(w))
            return false;
        v.text = w;
        if(w == "true" || w == "false") { v.type = JsonValue::BOOL; v.boolean = w == "true"; return true; }
        if(w == "null") { v.type = JsonValue::NUL; return true; }
        char* end = 0;
        const double d = std::strtod(w.c_str(), &end);
        if(end != w.c_str() && *end == '\0') { v.type = JsonValue::NUMBER; v.number = d; return true; }
        v.type = JsonValue::STRING;   // relaxed: an unquoted word
        return true;
    }
};

} // namespace

bool parseJson(const std::string& text, JsonValue& out, std::string& error)
{
    out = JsonValue();
    Reader r(text);
    return r.document(out, error);
}

} // namespace paras
