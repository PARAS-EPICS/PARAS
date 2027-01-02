// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file CalcEngineTest.cpp
 * @brief EPICS calc expressions (IOC/CalcEngine) and database link text
 *        (IOC/DbLink), including the expressions of the Danfysik SYS8X00
 *        templates.
 */
#include "CalcEngine.h"
#include "DbLink.h"
#include "Json.h"

#include <cmath>
#include <cstdio>
#include <string>

using namespace paras;

static int failures = 0;
#define CHECK(cond) do { if(!(cond)) { ++failures; \
    std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while(0)

static double calc(const std::string& text, double a = 0, double b = 0, double c = 0,
                   double d = 0, double e = 0, double val = 0)
{
    double args[12] = { a, b, c, d, e, 0, 0, 0, 0, 0, 0, 0 };
    double r = NAN;
    std::string error;
    if(!calcEvaluate(text, args, val, r, error))
        std::printf("  compile error in '%s': %s\n", text.c_str(), error.c_str());
    return r;
}

/** @brief True when `text` does not compile. */
static bool invalid(const std::string& text)
{
    CalcExpression e;
    std::string error;
    return !e.compile(text, error) && !error.empty();
}

/** @brief Checks: arithmetic and precedence. */
static void testArithmeticAndPrecedence()
{
    CHECK(calc("1+2*3") == 7);
    CHECK(calc("(1+2)*3") == 9);
    CHECK(calc("2^3^2") == 512);            // right-associative
    CHECK(calc("2**3") == 8);
    CHECK(calc("-2^2") == 4);               // unary binds tighter than ^ (EPICS)
    CHECK(calc("7%3") == 1 && calc("-7%3") == -1);
    CHECK(std::isnan(calc("1%0")));
    CHECK(std::isinf(calc("1/0")));
    CHECK(calc("0.95*A", 200) == 190);
    CHECK(calc("1+2<4") == 1);              // + before <
    CHECK(calc("1<2=1") == 1);              // < before =
    CHECK(calc("3&1=1") == 1);              // = before & : 3&(1=1)
    CHECK(calc("1|2&3") == 3);              // & before |
    CHECK(calc("0||1&&0") == 0);            // && before ||
    CHECK(calc("1?2:3") == 2 && calc("0?2:3") == 3);
    CHECK(calc("0?1:0?2:3") == 3);          // ?: right-associative
    CHECK(calc("0x10+1") == 17);
    CHECK(calc("1.5e2") == 150);
    CHECK(calc("") == 0);
}

/** @brief Checks: logical bitwise. */
static void testLogicalBitwise()
{
    CHECK(calc("!0") == 1 && calc("!5") == 0 && calc("NOT 0") == 1);
    CHECK(calc("A#1", 2) == 1 && calc("A#1", 1) == 0 && calc("A!=1", 2) == 1);
    CHECK(calc("A=1", 1) == 1 && calc("A==1", 2) == 0);
    CHECK(calc("6&3") == 2 && calc("6|3") == 7 && calc("6 XOR 3") == 5);
    CHECK(calc("6 AND 3") == 2 && calc("6 OR 3") == 7);
    CHECK(calc("~0") == -1);
    CHECK(calc("1<<4") == 16 && calc("256>>4") == 16);
    CHECK(calc("-16>>2") == -4 && calc("-16>>>28") == 15);   // arithmetic vs logical
    CHECK(calc("2143354372&4") == 4);       // mask above 2^30 kept
    CHECK(calc("4294967295&1") == 1);       // all-ones mask
}

/** @brief Checks: functions. */
static void testFunctions()
{
    CHECK(calc("ABS(-3)") == 3 && calc("SQR(3)") == 9 && calc("SQRT(16)") == 4);
    CHECK(calc("MAX(1,5,3)") == 5 && calc("MIN(4,2,8,6)") == 2);
    CHECK(calc("NINT(2.5)") == 3 && calc("NINT(-2.5)") == -3);
    CHECK(calc("FLOOR(2.7)") == 2 && calc("CEIL(2.1)") == 3);
    CHECK(calc("LOG(1000)") == 3 && std::fabs(calc("LN(EXP(2))") - 2) < 1e-12);
    CHECK(std::fabs(calc("SIN(PI/2)") - 1) < 1e-12 && std::fabs(calc("90*D2R") - std::acos(-1.0) / 2) < 1e-12);
    CHECK(calc("ATAN2(1,1)") == std::atan2(1.0, 1.0) && calc("FMOD(7,4)") == 3);
    CHECK(calc("ISNAN(A)", NAN) == 1 && calc("FINITE(1,2)") == 1 && calc("ISINF(1/0)") == 1);
    double r = calc("RNDM");
    CHECK(r >= 0 && r <= 1);
}

/** @brief Checks: assignment and VAL. */
static void testAssignmentAndVal()
{
    CHECK(calc("A:=A+1;A*2", 4) == 10);
    CHECK(calc("B:=3;C:=4;B*C") == 12);
    CHECK(calc("VAL+1", 0, 0, 0, 0, 0, 41) == 42);
}

/** @brief Checks: danfysik expressions. */
static void testDanfysikExpressions()
{
    // danfysik_sys80it_unimag.template STATE_DECODE
    const char* decode = "E=0?5:(C?9:(D?8:((B&131068)>0?3:(A?1:2))))";
    CHECK(calc(decode, 0, 0, 0, 0, 0) == 5);       // E=0 -> 5
    CHECK(calc(decode, 0, 0, 1, 0, 1) == 9);       // C -> 9
    CHECK(calc(decode, 0, 0, 0, 1, 1) == 8);       // D -> 8
    CHECK(calc(decode, 0, 4, 0, 0, 1) == 3);       // fault bits -> 3
    CHECK(calc(decode, 1, 0, 0, 0, 1) == 1);       // A -> 1
    CHECK(calc(decode, 0, 0, 0, 0, 1) == 2);       // else 2
    CHECK(calc("!((A>>1)&1)", 2) == 0 && calc("!((A>>1)&1)", 1) == 1);
    CHECK(calc("!((A>>23)&1)", 1 << 23) == 0);
    CHECK(calc("A#1&&A#2&&A#9&&A#10&&A#17", 3) == 1);
    CHECK(calc("A#1&&A#2&&A#9&&A#10&&A#17", 9) == 0);
    CHECK(calc("B?A:(-A)", 12.5, 1) == 12.5 && calc("B?A:(-A)", 12.5, 0) == -12.5);
    CHECK(calc("(A&2143354372)>0", 4) == 1 && calc("(A&2143354372)>0", 1) == 0);
}

/** @brief Checks: errors. */
static void testErrors()
{
    CHECK(invalid("1+"));
    CHECK(invalid("(1+2"));
    CHECK(invalid("FOO(1)"));
    CHECK(invalid("M+1"));                  // only A..L
    CHECK(invalid("ATAN2(1)"));
    CHECK(invalid("1 2"));
}

/** @brief Checks: links. */
static void testLinks()
{
    DbLink l;
    std::string e;
    CHECK(parseDbLink("", l, e) && l.type == DbLink::NONE);
    CHECK(parseDbLink("1.5", l, e) && l.type == DbLink::CONSTANT && l.isNumber && l.number == 1.5);
    CHECK(parseDbLink("0x30", l, e) && l.number == 48);
    CHECK(parseDbLink("@psu.proto getCurrent PS1", l, e) && l.type == DbLink::HARDWARE);
    CHECK(parseDbLink("DEV:I_RB CP", l, e) && l.type == DbLink::DATABASE && l.record == "DEV:I_RB" &&
          l.field == "VAL" && l.cp && !l.pp && !l.ms);
    CHECK(parseDbLink("DEV:POWER_OFF PP", l, e) && l.pp && !l.cp);
    CHECK(parseDbLink("DEV:I_RB.STAT NPP MS", l, e) && l.field == "STAT" && !l.pp && l.ms);
    CHECK(parseDbLink("X CPP NMS", l, e) && l.cp && l.cpp && !l.ms);
    CHECK(parseDbLink("X CA", l, e) && l.type == DbLink::DATABASE);
    CHECK(!parseDbLink("X FOO", l, e) && !e.empty());
}

/** @brief Checks: JSON. */
static void testJson()
{
    JsonValue v;
    std::string e;
    // QSRV group syntax, relaxed: an unquoted key and an unquoted word value
    CHECK(parseJson("{ \"G\": { \"+atomic\": false, a.b: {\"+type\": plain, \"+putorder\": 2} } }", v, e));
    CHECK(v.type == JsonValue::OBJECT && v.members.size() == 1 && v.members[0].first == "G");
    const JsonValue& g = v.members[0].second;
    CHECK(g.get("+atomic") && g.get("+atomic")->type == JsonValue::BOOL && !g.get("+atomic")->boolean);
    CHECK(g.get("a.b") && g.get("a.b")->get("+type")->text == "plain");
    CHECK(g.get("a.b")->get("+putorder")->number == 2);
    CHECK(g.members[1].first == "a.b");                      // key order kept
    CHECK(parseJson("[1, \"x\", null, true]", v, e) && v.items.size() == 4);
    CHECK(!parseJson("{ \"a\": }", v, e) && !e.empty());
    CHECK(!parseJson("{ \"a\": 1 ", v, e));
    CHECK(!parseJson("{ \"a\": \"unterminated }", v, e));
}

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    testJson();
    testArithmeticAndPrecedence();
    testLogicalBitwise();
    testFunctions();
    testAssignmentAndVal();
    testDanfysikExpressions();
    testErrors();
    testLinks();
    if(failures)
    {
        std::printf("CalcEngineTest: FAIL (%d)\n", failures);
        return 1;
    }
    std::printf("CalcEngineTest: PASS (precedence, logic, bitwise, functions, assignment, Danfysik expressions, links, JSON)\n");
    return 0;
}
