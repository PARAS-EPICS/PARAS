/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef DBPARSER_H
#define DBPARSER_H

#include <string>
#include <vector>

#include "DBRecord.h"

class DBParser
{
public:
    bool parseFile(const std::string& filename,
                   std::vector<DBRecordDef>& records);

    /* Same, from text already in memory (e.g. after macro expansion). The
     * text must stay alive for the call only. */
    bool parseText(const std::string& text,
                   std::vector<DBRecordDef>& records);

private:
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
