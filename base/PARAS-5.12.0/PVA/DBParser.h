/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file DBParser.h
 * @brief The .db file parser (dbLoadRecords): record(TYPE, "NAME") { field(F,
 *        "v") info(N, "v") }, with comments; macros are expanded before
 *        (ParasIoc.cpp).
 */
#ifndef DBPARSER_H
#define DBPARSER_H

#include <cstddef>
#include <map>
#include <string>
#include <vector>

#include "DBRecord.h"

/**
 * @brief The .db file parser, as EPICS dbLoadRecords reads databases.
 *
 * parseFile()/parseText() read `record`, `grecord` and top-level `alias`
 * entries into DBRecordDefs, merging a record defined twice (addOrMerge()).
 * Macros ($(P)) are expanded before parsing, by the caller (ParasIoc.cpp).
 */
class DBParser
{
public:
    bool parseFile(const std::string& filename,
                   std::vector<DBRecordDef>& records);

    /**
     * @brief Same, from text already in memory (e.g. after macro expansion).
     *
     * The text must stay alive for the call only.
     */
    bool parseText(const std::string& text,
                   std::vector<DBRecordDef>& records);

    /**
     * @brief Add `def` to `records` as EPICS dbLoadRecords does: a record whose
     *        name is already there is the same record again, and its fields,
     *        field types and info items are merged in (later values win).
     *
     * The type must then be the same, or "*" ("whatever type it has"); a
     * different type, or "*" for a record not yet defined, is an error. `index`
     * maps names to positions in `records`; pass the same map for every call on
     * one list (an empty map is rebuilt from `records`). On error, `error` says
     * why and `records` is unchanged.
     */
    static bool addOrMerge(std::vector<DBRecordDef>& records,
                           std::map<std::string, std::size_t>& index,
                           const DBRecordDef& def,
                           std::string& error);

private:
    /**
     * @brief Splits .db text into tokens (words, quoted strings, punctuation),
     *        skipping comments, and counts lines for error messages.
     */
    class Lexer
    {
    public:
        explicit Lexer(const std::string& text);

        bool next(std::string& token,
                  bool& quoted,
                  int& line);

        int currentLine() const;

        /* If the next non-blank character is '{', read the balanced
         * {...} block as it stands (quoted strings respected, lines
         * counted) into `out` and return true; else consume nothing. */
        bool rawBraced(std::string& out, bool& error);

    private:
        const std::string& _text;
        size_t _pos;
        int _line;

        void skipWhitespaceAndComments();
        bool parseQuoted(std::string& token);
        bool parseUnquoted(std::string& token);
    };

    static bool expect(Lexer& lexer,
                       const std::string& expected,
                       std::string& token,
                       bool& quoted,
                       int& line);

    static bool parseRecord(Lexer& lexer,
                            DBRecordDef& record);

    static bool parseField(Lexer& lexer,
                           DBRecordDef& record);

    static bool parseArgument(Lexer& lexer,
                              std::string& value,
                              bool& quoted,
                              int& line);
};

#endif
