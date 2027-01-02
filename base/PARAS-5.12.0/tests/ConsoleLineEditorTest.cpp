// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ConsoleLineEditorTest.cpp
 * @brief Shell/Console/ConsoleLineEditor.h: character-to-line assembly used by
 *        the FreeRTOS console (UART / POSIX simulator stdin).
 */
#include "Shell/Console/ConsoleLineEditor.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#define CHECK(cond) do { if(!(cond)) { \
    std::printf("ConsoleLineEditorTest FAILED %s:%d: %s\n", __FILE__, __LINE__, #cond); \
    std::exit(1); } } while(0)

using paras::shell::ConsoleLineEditor;

namespace {

/** @brief Feed a string; collect completed lines and all echo output. */
std::vector<std::string> feedAll(ConsoleLineEditor& ed, const std::string& in, std::string* echoOut = 0)
{
    std::vector<std::string> lines;
    std::string line, echo;
    for(size_t i = 0; i < in.size(); ++i)
    {
        if(ed.feed(in[i], line, echo))
            lines.push_back(line);
        if(echoOut)
            *echoOut += echo;
    }
    return lines;
}

} // namespace

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    {   /* LF, CR, CR LF each end one line; CR LF is not an extra empty line. */
        ConsoleLineEditor ed;
        std::vector<std::string> l = feedAll(ed, "dbl\npvlist\rdbpr TEST:AI\r\n\r\nhelp\n");
        CHECK(l.size() == 5);
        CHECK(l[0] == "dbl" && l[1] == "pvlist" && l[2] == "dbpr TEST:AI");
        CHECK(l[3] == "" && l[4] == "help");
    }
    {   /* Backspace and DEL edit; erasing past the start is harmless. */
        ConsoleLineEditor ed;
        std::vector<std::string> l = feedAll(ed, std::string("dbpx\bR\x7f") + "r\b\b\b\b\b\bdbl\n");
        CHECK(l.size() == 1 && l[0] == "dbl");
    }
    {   /* Control characters other than TAB are dropped. */
        ConsoleLineEditor ed;
        std::vector<std::string> l = feedAll(ed, std::string("db\x1b[Al\x01\t1\n"));
        CHECK(l.size() == 1 && l[0] == "db[Al\t1");
    }
    {   /* Echo for serial terminals. */
        ConsoleLineEditor ed(256, true);
        std::string echo;
        std::vector<std::string> l = feedAll(ed, "ab\bc\r", &echo);
        CHECK(l.size() == 1 && l[0] == "ac");
        CHECK(echo == "ab\b \bc\r\n");
    }
    {   /* No echo by default (the Linux terminal echoes in cooked mode). */
        ConsoleLineEditor ed;
        std::string echo;
        feedAll(ed, "abc\n", &echo);
        CHECK(echo.empty());
    }
    {   /* Over-long lines are truncated and flagged; the next line is clean. */
        ConsoleLineEditor ed(8);
        std::vector<std::string> l = feedAll(ed, "0123456789ABC\nok\n");
        CHECK(l.size() == 2 && l[0] == "01234567");
        CHECK(!ed.lastLineOverflowed() && l[1] == "ok");
        ConsoleLineEditor ed2(8);
        std::string line, echo;
        for(const char* p = "0123456789"; *p; ++p) ed2.feed(*p, line, echo);
        CHECK(ed2.feed('\n', line, echo) && ed2.lastLineOverflowed());
    }
    {   /* pending() exposes an unterminated line (end-of-input handling). */
        ConsoleLineEditor ed;
        std::string line, echo;
        ed.feed('d', line, echo); ed.feed('b', line, echo);
        CHECK(ed.pending() == "db");
    }
    std::puts("ConsoleLineEditorTest: PASS (CR/LF/CRLF, editing, control chars, echo, overflow)");
    return 0;
}
