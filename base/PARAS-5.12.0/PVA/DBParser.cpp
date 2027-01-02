// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file DBParser.cpp
 * @brief The .db file parser (dbLoadRecords): record(TYPE, "NAME") { field(F,
 *        "v") info(N, "v") }, with comments; macros are expanded before
 *        (ParasIoc.cpp).
 *
 * A record defined twice is merged, record("*", ...) adds to an existing one
 * (addOrMerge), as EPICS does. alias("NAME") inside a record and
 * alias("RECORD", "NAME") after it give a record other names.
 */
#include "DBParser.h"

#include <cctype>
#include <cstdio>
#include <fstream>
#include <sstream>
#include "PVALog.h"

/**
 * @brief A lexer over `text`, from line 1. The text is not copied and must
 *        outlive the lexer.
 */
DBParser::Lexer::Lexer(const std::string& text)
    : _text(text),
      _pos(0),
      _line(1)
{
}

/**
 * @brief A braced value taken as raw text up to its matching '}' (nesting and
 *        strings respected), as EPICS allows for JSON in info(name, {...}).
 */
bool DBParser::Lexer::rawBraced(std::string& out, bool& error)
{
    error = false;
    skipWhitespaceAndComments();
    if(_pos >= _text.size() || _text[_pos] != '{')
        return false;
    const size_t start = _pos;
    int depth = 0;
    bool inString = false;
    for(; _pos < _text.size(); ++_pos)
    {
        const char c = _text[_pos];
        if(c == '\n')
            ++_line;
        if(inString)
        {
            if(c == '\\' && _pos + 1 < _text.size())
                ++_pos;
            else if(c == '"')
                inString = false;
            continue;
        }
        if(c == '"')
            inString = true;
        else if(c == '{')
            ++depth;
        else if(c == '}' && --depth == 0)
        {
            ++_pos;
            out = _text.substr(start, _pos - start);
            return true;
        }
    }
    error = true;   // unbalanced: end of file inside { ... }
    return true;
}

/** @brief The line the lexer is on (1-based), for error messages. */
int DBParser::Lexer::currentLine() const
{
    return _line;
}

/**
 * @brief Skip spaces and '#' comments (to the end of the line), counting lines
 *        for error messages.
 */
void DBParser::Lexer::skipWhitespaceAndComments()
{
    while(_pos < _text.size())
    {
        char c = _text[_pos];

        /*
         * Whitespace
         */
        if(std::isspace(static_cast<unsigned char>(c)))
        {
            if(c == '\n')
                ++_line;

            ++_pos;
            continue;
        }

        /*
         * EPICS database comment:
         *
         * # everything until end of line
         */
        if(c == '#')
        {
            while(_pos < _text.size() &&
                  _text[_pos] != '\n')
            {
                ++_pos;
            }

            continue;
        }

        break;
    }
}

/** @brief A "quoted" string, with C escapes (\\n, \\t, \", \\ ...). */
bool DBParser::Lexer::parseQuoted(std::string& token)
{
    token.clear();

    /*
     * Current character must be '"'
     */
    if(_pos >= _text.size() ||
       _text[_pos] != '"')
    {
        return false;
    }

    ++_pos;

    while(_pos < _text.size())
    {
        char c = _text[_pos++];

        /*
         * End of quoted string
         */
        if(c == '"')
            return true;

        /*
         * Escape sequence
         */
        if(c == '\\')
        {
            if(_pos >= _text.size())
                return false;

            char escaped = _text[_pos++];

            switch(escaped)
            {
                case 'a':
                    token += '\a';
                    break;

                case 'b':
                    token += '\b';
                    break;

                case 'f':
                    token += '\f';
                    break;

                case 'n':
                    token += '\n';
                    break;

                case 'r':
                    token += '\r';
                    break;

                case 't':
                    token += '\t';
                    break;

                case 'v':
                    token += '\v';
                    break;

                case '\\':
                    token += '\\';
                    break;

                case '"':
                    token += '"';
                    break;

                case '\'':
                    token += '\'';
                    break;

                case '?':
                    token += '?';
                    break;

                default:
                    /*
                     * Keep unknown escapes rather than
                     * silently losing the character.
                     */
                    token += escaped;
                    break;
            }

            continue;
        }

        /*
         * Normal character
         */
        token += c;
    }

    /*
     * Reached EOF without closing quote.
     */
    return false;
}

/** @brief A bare word: it ends at whitespace or one of ( ) { } , */
bool DBParser::Lexer::parseUnquoted(std::string& token)
{
    token.clear();

    while(_pos < _text.size())
    {
        char c = _text[_pos];

        /*
         * Unquoted token ends at whitespace
         * or DB syntax punctuation.
         */
        if(std::isspace(static_cast<unsigned char>(c)) ||
           c == '(' ||
           c == ')' ||
           c == '{' ||
           c == '}' ||
           c == ',')
        {
            break;
        }

        /*
         * '#' begins a comment.
         */
        if(c == '#')
            break;

        token += c;
        ++_pos;
    }

    return !token.empty();
}

/** @brief The next token and whether it was quoted, with its line number. */
bool DBParser::Lexer::next(std::string& token,
                           bool& quoted,
                           int& line)
{
    skipWhitespaceAndComments();

    if(_pos >= _text.size())
        return false;

    line = _line;

    char c = _text[_pos];

    /*
     * Punctuation is returned as a token.
     */
    if(c == '(' ||
       c == ')' ||
       c == '{' ||
       c == '}' ||
       c == ',')
    {
        token.assign(1, c);
        quoted = false;
        ++_pos;
        return true;
    }

    /*
     * Quoted string
     */
    if(c == '"')
    {
        quoted = true;
        return parseQuoted(token);
    }

    /*
     * Normal unquoted token
     */
    quoted = false;
    return parseUnquoted(token);
}


/** @brief The next token must be `expected`, otherwise a syntax error. */
bool DBParser::expect(Lexer& lexer,
                      const std::string& expected,
                      std::string& token,
                      bool& quoted,
                      int& line)
{
    if(!lexer.next(token, quoted, line))
    {
        PVA_LOG(LogLevel::ERROR,
                     "DBParser: expected '%s' at end of file",
                     expected.c_str());

        return false;
    }

    if(token != expected)
    {
        PVA_LOG(LogLevel::ERROR,
                     "DBParser: line %d: expected '%s', got '%s'",
                     line,
                     expected.c_str(),
                     token.c_str());

        return false;
    }

    return true;
}


/** @brief One argument of a construct; a missing one is a syntax error. */
bool DBParser::parseArgument(Lexer& lexer,
                             std::string& value,
                             bool& quoted,
                             int& line)
{
    if(!lexer.next(value, quoted, line))
    {
        PVA_LOG(LogLevel::ERROR,
                     "DBParser: line %d: missing argument",
                     lexer.currentLine());

        return false;
    }

    return true;
}


/**
 * @brief Parse one `record(TYPE, "NAME") { ... }` after the keyword: the type
 *        and name, then the body with field(), info() and alias() entries.
 *
 * @return false with an error logged (file and line) on a syntax error
 */
bool DBParser::parseRecord(Lexer& lexer,
                           DBRecordDef& record)
{
    std::string token;
    bool quoted = false;
    int line = lexer.currentLine();

    /*
     * record(
     */
    if(!expect(lexer, "(", token, quoted, line))
        return false;

    /*
     * Record type
     *
     * Example:
     *
     * record(ai,...
     */
    if(!parseArgument(lexer, record.type, quoted, line))
        return false;

    if(record.type.empty())
    {
        PVA_LOG(LogLevel::ERROR,
                     "DBParser: line %d: empty record type",
                     line);

        return false;
    }

    /*
     * Comma
     */
    if(!expect(lexer, ",", token, quoted, line))
        return false;

    /*
     * Record name
     *
     * Example:
     *
     * record(ai, TEST:AI)
     */
    if(!parseArgument(lexer, record.name, quoted, line))
        return false;

    if(record.name.empty())
    {
        PVA_LOG(LogLevel::ERROR,
                     "DBParser: line %d: empty record name",
                     line);

        return false;
    }

    /*
     * )
     */
    if(!expect(lexer, ")", token, quoted, line))
        return false;

    /*
     * {
     */
    if(!expect(lexer, "{", token, quoted, line))
        return false;

    return true;
}


/** @brief field(NAME, "value") inside a record body. */
bool DBParser::parseField(Lexer& lexer,
                          DBRecordDef& record)
{
    std::string fieldName;
    std::string second;

    std::string token;
    bool quoted = false;
    int line = lexer.currentLine();

    /*
     * field(
     */
    if(!expect(lexer, "(", token, quoted, line))
        return false;

    /*
     * Field name
     */
    if(!parseArgument(lexer,
                      fieldName,
                      quoted,
                      line))
    {
        return false;
    }

    if(fieldName.empty())
    {
        PVA_LOG(LogLevel::ERROR,
                     "DBParser: line %d: empty field name",
                     line);

        return false;
    }

    /*
     * Comma
     */
    if(!expect(lexer, ",", token, quoted, line))
        return false;

    /*
     * Second argument.
     *
     * We don't yet know if this is the field's VALUE (the
     * ordinary two-argument form) or its TYPE (the three-argument
     * form below) -- that depends on what follows it.
     *
     * field(VAL, 12.5)
     * field(DESC, "Analog input")
     */
    if(!parseArgument(lexer,
                      second,
                      quoted,
                      line))
    {
        return false;
    }

    /*
     * Peek at what follows: ')' means the two-argument form
     * above, ',' means a third argument is coming.
     */
    if(!lexer.next(token, quoted, line))
    {
        PVA_LOG(LogLevel::ERROR,
                     "DBParser: line %d: unterminated field(...) "
                     "for field '%s'",
                     line,
                     fieldName.c_str());

        return false;
    }

    if(token == ")")
    {
        /*
         * EPICS behavior:
         * if a field appears more than once,
         * the later value wins.
         */
        record.fields[fieldName] = second;

        return true;
    }

    if(token != ",")
    {
        PVA_LOG(LogLevel::ERROR,
                     "DBParser: line %d: expected ',' or ')' "
                     "after field('%s', ...), got '%s'",
                     line,
                     fieldName.c_str(),
                     token.c_str());

        return false;
    }

    /*
     * Three-argument form:
     *
     * field(field_name, field_type, field_value)
     *
     * Used by record types (e.g. "structure") that build their
     * TypeDef schema generically from the .db file instead of
     * from a fixed, hardcoded layout. 'second' was the type,
     * 'value' is the value.
     */
    std::string value;

    if(!parseArgument(lexer,
                      value,
                      quoted,
                      line))
    {
        return false;
    }

    if(!expect(lexer, ")", token, quoted, line))
        return false;

    record.fieldTypes[fieldName] = second;
    record.fields[fieldName] = value;

    return true;
}


/**
 * @brief A record defined again adds to (and overrides) the first definition's
 *        fields and info, as in EPICS; its type must be the same, or "*" ("add
 *        to the existing record").
 *
 * "*" for a record that does not exist is an error.
 */
bool DBParser::addOrMerge(std::vector<DBRecordDef>& records,
                          std::map<std::string, std::size_t>& index,
                          const DBRecordDef& def,
                          std::string& error)
{
    if(index.size() != records.size())
    {
        index.clear();
        for(std::size_t i = 0; i < records.size(); ++i)
            index[records[i].name] = i;
    }
    std::map<std::string, std::size_t>::const_iterator it = index.find(def.name);
    if(it == index.end())
    {
        if(def.type == "*")
        {
            error = "record(\"*\", \"" + def.name + "\"): no such record (\"*\" adds fields to an existing record)";
            return false;
        }
        index[def.name] = records.size();
        records.push_back(def);
        return true;
    }
    DBRecordDef& old = records[it->second];
    if(def.type != "*" && def.type != old.type)
    {
        error = "record " + def.name + " is a " + old.type + "; it cannot be redefined as " + def.type;
        return false;
    }
    for(std::map<std::string, std::string>::const_iterator f = def.fields.begin(); f != def.fields.end(); ++f)
        old.fields[f->first] = f->second;
    for(std::map<std::string, std::string>::const_iterator f = def.fieldTypes.begin(); f != def.fieldTypes.end(); ++f)
        old.fieldTypes[f->first] = f->second;
    for(std::map<std::string, std::string>::const_iterator f = def.info.begin(); f != def.info.end(); ++f)
        old.info[f->first] = f->second;
    old.aliases.insert(old.aliases.end(), def.aliases.begin(), def.aliases.end());
    return true;
}

/**
 * @brief Read a .db file and parse it (parseText); a missing file is an error.
 */
bool DBParser::parseFile(
    const std::string& filename,
    std::vector<DBRecordDef>& records)
{
    std::ifstream file(filename);

    if(!file.is_open())
    {
        PVA_LOG(LogLevel::ERROR,
                     "DBParser: cannot open '%s'",
                     filename.c_str());

        return false;
    }

    /*
     * Read complete file.
     */
    std::ostringstream buffer;
    buffer << file.rdbuf();

    return parseText(buffer.str(), records);
}

/**
 * @brief Parse .db text: record(TYPE, "NAME") { field(...) info(...) alias(...)
 *        } blocks (grecord is the same) and top-level alias(RECORD, NAME);
 *        anything else is an error.
 *
 * Stops at the first error, with its line.
 */
bool DBParser::parseText(
    const std::string& text,
    std::vector<DBRecordDef>& records)
{
    Lexer lexer(text);

    records.clear();
    std::map<std::string, std::size_t> index;

    std::string token;
    bool quoted = false;
    int line = 1;

    while(lexer.next(token, quoted, line))
    {
        /*
         * record(...)
         */
        if(token == "record" || token == "grecord")   /* grecord: old synonym */
        {
            DBRecordDef record;

            if(!parseRecord(lexer, record))
            {
                PVA_LOG(LogLevel::ERROR,
                             "DBParser: failed to parse record "
                             "near line %d",
                             line);

                return false;
            }

            /*
             * Parse contents of record body.
             */
            while(true)
            {
                if(!lexer.next(token, quoted, line))
                {
                    PVA_LOG(LogLevel::ERROR,
                                 "DBParser: line %d: "
                                 "unexpected end of file inside record '%s'",
                                 line,
                                 record.name.c_str());

                    return false;
                }

                /*
                 * End of record.
                 */
                if(token == "}")
                    break;

                /*
                 * field(...)
                 */
                if(token == "field")
                {
                    if(!parseField(lexer, record))
                    {
                        PVA_LOG(LogLevel::ERROR,
                                     "DBParser: failed to parse field "
                                     "near line %d in record '%s'",
                                     line,
                                     record.name.c_str());

                        return false;
                    }

                    continue;
                }

                /*
                 * info(name, value): value is a string, or a JSON
                 * object written inline (EPICS 7, e.g. Q:group).
                 */
                if(token == "info")
                {
                    std::string name, value;
                    bool q = false, bad = false;
                    int l = 0;
                    if(!expect(lexer, "(", token, q, l) || !lexer.next(name, q, l))
                    {
                        PVA_LOG(LogLevel::ERROR, "DBParser: line %d: malformed info() in record '%s'",
                                line, record.name.c_str());
                        return false;
                    }
                    if(!expect(lexer, ",", token, q, l))
                    {
                        PVA_LOG(LogLevel::ERROR, "DBParser: line %d: info(%s: expected ','",
                                line, name.c_str());
                        return false;
                    }
                    if(!lexer.rawBraced(value, bad))
                    {
                        if(!lexer.next(value, q, l))
                        {
                            PVA_LOG(LogLevel::ERROR, "DBParser: line %d: info(%s: missing value",
                                    line, name.c_str());
                            return false;
                        }
                    }
                    else if(bad)
                    {
                        PVA_LOG(LogLevel::ERROR, "DBParser: line %d: info(%s: unbalanced '{' in record '%s'",
                                line, name.c_str(), record.name.c_str());
                        return false;
                    }
                    if(!expect(lexer, ")", token, q, l))
                    {
                        PVA_LOG(LogLevel::ERROR, "DBParser: line %d: info(%s: expected ')'",
                                line, name.c_str());
                        return false;
                    }
                    record.info[name] = value;
                    continue;
                }

                /*
                 * alias("NAME"): another name for this record.
                 */
                if(token == "alias")
                {
                    std::string name;
                    bool q = false;
                    int l = 0;
                    if(!expect(lexer, "(", token, q, l) || !lexer.next(name, q, l) ||
                       !expect(lexer, ")", token, q, l) || name.empty())
                    {
                        PVA_LOG(LogLevel::ERROR, "DBParser: line %d: malformed alias() in record '%s'",
                                line, record.name.c_str());
                        return false;
                    }
                    record.aliases.push_back(name);
                    continue;
                }

                /*
                 * Anything else inside a record is not supported.
                 */
                PVA_LOG(LogLevel::ERROR,
                             "DBParser: line %d: "
                             "unsupported construct '%s' "
                             "inside record '%s'",
                             line,
                             token.c_str(),
                             record.name.c_str());

                return false;
            }

            std::string mergeError;
            if(!addOrMerge(records, index, record, mergeError))
            {
                PVA_LOG(LogLevel::ERROR, "DBParser: line %d: %s", line, mergeError.c_str());
                return false;
            }
            continue;
        }

        /*
         * alias("RECORD", "NAME") at top level: the record must be defined
         * above, as EPICS requires.
         */
        if(token == "alias")
        {
            std::string target, name;
            bool q = false;
            int l = 0;
            if(!expect(lexer, "(", token, q, l) || !lexer.next(target, q, l) ||
               !expect(lexer, ",", token, q, l) || !lexer.next(name, q, l) ||
               !expect(lexer, ")", token, q, l) || name.empty())
            {
                PVA_LOG(LogLevel::ERROR, "DBParser: line %d: malformed alias(record, name)", line);
                return false;
            }
            if(index.size() != records.size())
            {
                index.clear();
                for(std::size_t i = 0; i < records.size(); ++i)
                    index[records[i].name] = i;
            }
            std::map<std::string, std::size_t>::const_iterator r = index.find(target);
            if(r == index.end())
            {
                PVA_LOG(LogLevel::ERROR, "DBParser: line %d: alias(%s, %s): no record '%s' above",
                        line, target.c_str(), name.c_str(), target.c_str());
                return false;
            }
            records[r->second].aliases.push_back(name);
            continue;
        }

        /*
         * Anything else at top level (path, include, ...) is not supported.
         */
        PVA_LOG(LogLevel::ERROR,
                     "DBParser: line %d: "
                     "unexpected token '%s'",
                     line,
                     token.c_str());

        return false;
    }

    return true;
}
