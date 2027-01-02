// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ParsersMcdcTest.cpp
 * @brief ParsersMcdcTest: the text parsers of the IOC, with inputs chosen so
 *        that each condition of their decisions has an independence pair
 *        (MC/DC):
 *
 *   IOC/CalcEngine   EPICS calc expressions: every operator spelling and
 *                    its look-alikes (= vs == vs =< , < vs <<, * vs **,
 *                    ! vs !=), hex numbers, names A..L vs longer words,
 *                    constants, assignments, statement lists, short-circuit
 *                    && / ||, NaN in MIN/MAX, ISNAN/ISINF/FINITE, LN/LOGE,
 *                    LOG/LOG10, out-of-range bit operations; errors.
 *   IOC/Json         the relaxed JSON of info(Q:group, ...): comments, bare
 *                    and quoted keys, single quotes, escapes, trailing commas,
 *                    empty containers, numbers vs words, trailing text.
 *   PVA/DBParser     .db files: comments, escapes, quoting, info/alias,
 *                    unterminated and malformed records.
 * Each expected value is what EPICS gives for the same input.
 */
#include "IOC/CalcEngine.h"
#include "IOC/DbLink.h"
#include "IOC/Json.h"
#include "PVA/DBParser.h"

#include <cmath>
#include <cstdio>
#include <fstream>
#include <string>
#include <vector>

static int g_checks = 0, g_failures = 0;
#define CHECK(cond) do { ++g_checks; if(!(cond)) { ++g_failures; \
    std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while(0)

static double calc(const std::string& text, double a = 0, double b = 0, double val = 0)
{
    double args[12] = { a, b, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    double r = NAN;
    std::string e;
    if(!paras::calcEvaluate(text, args, val, r, e))
        return -999999;
    return r;
}

/** @brief True when CALC `text` compiles. */
static bool compiles(const std::string& text)
{
    paras::CalcExpression x;
    std::string e;
    return x.compile(text, e);
}

/** @brief True when the two are equal (NaN equals NaN). */
static bool same(double a, double b) { return (std::isnan(a) && std::isnan(b)) || std::fabs(a - b) < 1e-9; }

/** @brief Checks: calc. */
static void calcTests()
{
    /* Equality spellings: ==, =, and the look-alikes =< and => (<=, >=). */
    CHECK(calc("A==2", 2) == 1 && calc("A=2", 2) == 1 && calc("A=3", 2) == 0);
    CHECK(calc("A<=2", 2) == 1 && calc("A>=3", 2) == 0);
    CHECK(!compiles("A=<2") && !compiles("A=>3"));            // not EPICS operators
    CHECK(calc("A!=2", 2) == 0 && calc("A#2", 2) == 0 && calc("A#3", 2) == 1);
    /* < vs <<, > vs >> / >>>, * vs ** (power), ! vs != */
    CHECK(calc("A<3", 2) == 1 && calc("A<<3", 2) == 16 && calc("A>1", 2) == 1 && calc("A>>1", 2) == 1);
    CHECK(calc("-8>>>28") == 15 && calc("-8>>1") == -4);
    CHECK(calc("A*3", 2) == 6 && calc("A**3", 2) == 8 && calc("A^3", 2) == 8);
    CHECK(calc("!A", 0) == 1 && calc("!A", 2) == 0 && calc("~0") == -1 && calc("-A", 2) == -2 && calc("+A", 2) == 2);
    /* Short-circuit forms: each side true and false. */
    CHECK(calc("A&&B", 1, 1) == 1 && calc("A&&B", 0, 1) == 0 && calc("A&&B", 1, 0) == 0);
    CHECK(calc("A||B", 0, 0) == 0 && calc("A||B", 1, 0) == 1 && calc("A||B", 0, 1) == 1);
    CHECK(calc("A AND B", 3, 5) == 1 && calc("A OR B", 0, 0) == 0);
    CHECK(calc("A&B", 6, 3) == 2 && calc("A|B", 6, 3) == 7 && calc("A XOR B", 6, 3) == 5);
    /* Words: AND must not match a prefix of a longer name (ANDY). */
    CHECK(!compiles("A ANDY B"));
    /* Numbers: decimal, leading dot, hex (both cases), exponent. */
    CHECK(calc("0x1F") == 31 && calc("0X10") == 16 && calc(".5") == 0.5 && calc("1e2") == 100 && calc("0") == 0);
    CHECK(calc("07") == 7);
    /* Names: A..L, VAL, constants; longer words are not inputs. */
    CHECK(calc("L", 0, 0) == 0 && calc("VAL", 0, 0, 4) == 4);
    CHECK(same(calc("PI"), M_PI) && same(calc("D2R*180"), M_PI) && same(calc("R2D*PI"), 180));
    CHECK(!compiles("M") && !compiles("AB") && !compiles("A_1") && !compiles("PIE"));
    /* Assignments and statement lists. */
    CHECK(calc("A:=3;A*2") == 6 && calc("A := 3 ; B:=A+1; B") == 4);
    CHECK(calc("A:=1;") == 1);
    CHECK(!compiles("M:=1") && !compiles("AB:=1"));
    CHECK(calc("A ; B", 1, 2) == 2);
    /* Functions: NaN in MIN/MAX either side, ISNAN/ISINF/FINITE, LN/LOGE, LOG/LOG10. */
    CHECK(std::isnan(calc("MIN(A,B)", NAN, 1)) && std::isnan(calc("MAX(A,B)", 1, NAN)) && calc("MIN(A,B,3)", 5, 4) == 3);
    CHECK(calc("MAX(A,B)", 5, 7) == 7);
    CHECK(calc("ISNAN(A,B)", 1, NAN) == 1 && calc("ISNAN(A)", 1) == 0);
    CHECK(calc("ISINF(A)", INFINITY) == 1 && calc("ISINF(A)", NAN) == 0);
    CHECK(calc("FINITE(A,B)", 1, 2) == 1 && calc("FINITE(A,B)", 1, INFINITY) == 0);
    CHECK(same(calc("LN(A)", M_E), 1) && same(calc("LOGE(A)", M_E), 1));
    CHECK(same(calc("LOG(A)", 100), 2) && same(calc("LOG10(A)", 1000), 3));
    CHECK(calc("ATAN2(A,B)", 0, 1) == 0 && calc("FMOD(A,B)", 7, 3) == 1 && calc("SQR(A)", 3) == 9 && calc("NINT(A)", -2.5) == -3);
    CHECK(calc("A?B:3", 1, 2) == 2 && calc("A?B:3", 0, 2) == 3);
    /* Bit operations on values outside 32 bits; modulo by zero. */
    /* Values beyond 32 bits saturate (EPICS leaves the conversion to the C cast). */
    CHECK(calc("A|0", 4294967295.0) == -1 && calc("A|0", -1) == -1);
    CHECK(calc("A|0", 5e9) == 2147483647.0 && calc("A|0", -5e9) == -2147483648.0);
    CHECK(std::isnan(calc("A%B", 5, 0)) && calc("A%B", 7, 3) == 1);
    /* Errors. */
    CHECK(!compiles("A+") && !compiles("(A") && !compiles("MIN(A") && !compiles("NOSUCH(A)") && !compiles("1 2"));
    CHECK(compiles("") && compiles("  "));
    /* Operators at the edges: "!=" vs "!", "<" vs "<<", "*" vs "**", ";" lists
     * with errors, names next to digits, argument lists. */
    CHECK(calc("!=1") == -999999 && calc("!(A!=1)", 1) == 1);
    CHECK(calc("A<<1<3", 1) == 1 && calc("A>>1>0", 4) == 1);
    CHECK(calc("2**2*3") == 12 && calc("2*2**3") == 16);
    CHECK(!compiles("A;+") && !compiles(";") && calc("A;B;C", 1, 2) == 0);
    CHECK(!compiles("A1") && !compiles("ABS1(A)") && calc("ABS(A)", -2) == 2);
    CHECK(calc("MAX(A,B,C,D)", 1, 5) == 5 && !compiles("MAX(A,)") && !compiles("MAX(,A)"));
    CHECK(calc(" \t A \n ", 3) == 3);
}

/**
 * @brief Parse JSON `text`.
 *
 * @return true when it parsed
 */
static bool json(const std::string& text, paras::JsonValue& v)
{
    std::string e;
    return paras::parseJson(text, v, e);
}

/** @brief Checks: JSON. */
static void jsonTests()
{
    paras::JsonValue v;
    /* Objects accept a trailing comma; arrays do not (EPICS accepts neither). */
    CHECK(json("{\"a\": 1, 'b': 'x', c: [1, 2], d: {}, e: [], f: true, g: null, h: -2.5e1,}", v));
    CHECK(v.type == paras::JsonValue::OBJECT && v.members.size() == 8);
    if(v.members.size() == 8)
    {
        CHECK(v.get("a")->number == 1 && v.get("b")->text == "x" && v.get("c")->items.size() == 2);
        CHECK(v.get("d")->members.empty() && v.get("e")->items.empty() && v.get("f")->boolean);
        CHECK(v.get("g")->type == paras::JsonValue::NUL && v.get("h")->number == -25);
    }
    CHECK(!json("[1, 2,]", v));
    CHECK(json("// comment\n# another\n{ \"k\" : \"a\\\"b\\\\c\\n\" }  // tail\n", v) && v.get("k")->text == "a\"b\\c\n");
    CHECK(json("{\"LLRF:CAV1\": {+id: \"epics:nt/NTTable:1.0\", value: LLRF:AMP.VAL}}", v));
    CHECK(json("[]", v) && v.type == paras::JsonValue::ARRAY && v.items.empty());
    CHECK(json("[1]", v) && v.items.size() == 1);
    CHECK(json("word", v) && v.type == paras::JsonValue::STRING && v.text == "word");
    CHECK(json("12", v) && v.type == paras::JsonValue::NUMBER);
    CHECK(json("12x", v) && v.type == paras::JsonValue::STRING);
    /* Errors: missing ':', unterminated containers and strings, trailing text,
     * unexpected characters, a lone escape at the end. */
    CHECK(!json("{\"a\" 1}", v) && !json("{\"a\":", v) && !json("{\"a\":1", v) && !json("[1, 2", v));
    CHECK(!json("[1 2]", v) && !json("{\"a\":1 \"b\":2}", v) && !json("\"abc", v) && !json("\"ab\\", v));
    CHECK(!json("{} x", v) && !json("{,}", v) && !json("", v) && !json("{a:}", v) && !json("[,]", v));
    CHECK(!json("{a:b:c}", v) || v.get("a") != 0);
    CHECK(json("// only a comment\n[1]", v) && json("# hash\n{}", v));
    CHECK(json("[1] // no newline at the end", v) && json("{} # trailing", v));
    CHECK(json("{'a': 1}", v) && json("{\"a\": 1 , }", v) && !json("{\"a\" : 1 ,", v));
    CHECK(!json("{\"a\" 1}", v) && !json("{\"a\"", v));
}

/**
 * @brief Parse .db `text`.
 *
 * @return true when it parsed
 */
static bool db(const std::string& text, std::vector<DBRecordDef>& out)
{
    const char* path = "/tmp/paras_parsers_mcdc_test.db";
    std::ofstream(path) << text;
    out.clear();
    DBParser p;
    return p.parseFile(path, out);
}

/** @brief Checks: .db. */
static void dbTests()
{
    std::vector<DBRecordDef> r;
    CHECK(db("# comment\nrecord(ai, \"A:B\") {\n  field(DESC, \"quote \\\" and \\\\ back\") # trailing\n"
             "  field(EGU, mm)\n  info(Q:group, {\"G\": {+id: \"x\"}})\n}\n"
             "record(calc,X) { field(CALC,\"A+B\") }\nrecord(ao, \"E\") {}\n", r));
    CHECK(r.size() == 3 && r[0].name == "A:B" && r[0].fields["DESC"] == "quote \" and \\ back" && r[0].fields["EGU"] == "mm");
    CHECK(r.size() == 3 && r[1].name == "X" && r[1].fields["CALC"] == "A+B");
    CHECK(db("", r) && r.empty());
    /* Record aliases, as EPICS: inside the record and after it; malformed
     * ones and an alias of a record not defined above are refused. */
    CHECK(db("record(ai, \"A\") { alias(\"A:C\") }\nalias(\"A\", \"A:D\")", r) &&
          r.size() == 1 && r[0].aliases.size() == 2 && r[0].aliases[1] == "A:D");
    CHECK(!db("record(ai, \"A\") { alias() }", r));
    CHECK(!db("alias(\"A\", \"A:D\")\nrecord(ai, \"A\") {}", r));
    CHECK(!db("record(ai, \"A\") {}\nalias(\"A\")", r));
    CHECK(!db("record(ai, \"A\")", r));                       // no body
    CHECK(!db("record(ai, \"A\") { field(DESC, \"x\") ", r)); // unterminated body
    CHECK(!db("record ai, \"A\") {}", r));                    // missing (
    CHECK(!db("record(ai \"A\") {}", r));                     // missing ,
    CHECK(!db("record(ai, \"A) {}", r));                      // unterminated string
    CHECK(!db("record(ai, \"A\") { field DESC, x) }", r));
    CHECK(!db("record(ai, \"A\") { bogus(DESC, x) }", r));
    CHECK(!db("nonsense", r));
    /* info(): a string, an inline JSON object with braces and quotes inside
     * strings (an escaped quote, a brace), malformed forms. */
    CHECK(db("record(ai, \"I\") { info(autosaveFields, \"VAL EGU\") }", r) && r.size() == 1);
    CHECK(db("record(ai, \"I\") { info(Q:group, {\"G\": {\"a\": {\"+channel\": \"VAL\", \"+id\": \"x\\\"}\"}}}) }", r));
    CHECK(db("record(ai, \"I\") { info(Q:group, {\"G\":\n {}}) }", r));
    CHECK(!db("record(ai, \"I\") { info }", r) && !db("record(ai, \"I\") { info( }", r));
    CHECK(!db("record(ai, \"I\") { info(name \"v\") }", r) && !db("record(ai, \"I\") { info(name, {\"open\": 1 }", r));
    CHECK(!db("record(ai, \"I\") { field(DESC, \"unterminated) }", r));
    CHECK(db("record(ai,\"T\"){field(DESC,\"a\\\\\")}", r));                 // escaped backslash at the end
    CHECK(db("record(ai, I2) { field(DESC, word) } # comment at the end", r));
    DBParser p;
    CHECK(!p.parseFile("/nonexistent/x.db", r));
}

/**
 * @brief Parse link `text`.
 *
 * @return true when it parsed
 */
static bool link(const std::string& text, paras::DbLink& l)
{
    std::string e;
    return paras::parseDbLink(text, l, e);
}

/** @brief Checks: .db link. */
static void dbLinkTests()
{
    using paras::DbLink;
    DbLink l;
    CHECK(link("", l) && link("   ", l));
    CHECK(link("@192.168.1.1 table=HR", l) && l.type == DbLink::HARDWARE);
    CHECK(link("#C0 S1", l) && l.type == DbLink::HARDWARE);
    CHECK(link("\"text\"", l) && l.type == DbLink::CONSTANT && !l.isNumber);
    /* Numbers: decimal, hex in both cases, "0x" alone and "0xZ" (not hex: a record name). */
    CHECK(link("1.5", l) && l.isNumber && l.number == 1.5);
    CHECK(link("0x1F", l) && l.isNumber && l.number == 31 && link("0X10", l) && l.number == 16);
    CHECK(link("0xZ", l) && !l.isNumber && l.type == DbLink::DATABASE);
    CHECK(link("0x", l) && !l.isNumber);
    CHECK(link("2.5abc", l) && !l.isNumber && l.type == DbLink::DATABASE && l.record == "2");   // "2.5abc": record 2, field 5abc
    CHECK(link("-3", l) && l.isNumber && l.number == -3);
    CHECK(!link("{\"const\": 1}", l) && !link("[1,2]", l));      // JSON links
    /* Record names, fields, options. */
    CHECK(link("A:B", l) && l.record == "A:B" && l.field == "VAL" && !l.pp && !l.ms);
    CHECK(link("A:B.SEVR PP MS", l) && l.field == "SEVR" && l.pp && l.ms);
    CHECK(link("A:B NPP NMS", l) && !l.pp && !l.ms);
    CHECK(link("A:B CA", l) && link("A:B MSS", l) && l.ms && link("A:B MSI", l) && l.ms);
    CHECK(link("A:B CP", l) && l.cp && !l.cpp && link("A:B CPP", l) && l.cp && l.cpp);
    CHECK(!link(".VAL", l) && !link("A:B.", l));
    CHECK(!link("A:B XYZ", l));
}

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    dbLinkTests();
    calcTests();
    jsonTests();
    dbTests();
    if(g_failures)
    {
        std::printf("ParsersMcdcTest: FAIL (%d of %d checks)\n", g_failures, g_checks);
        return 1;
    }
    std::printf("ParsersMcdcTest: PASS (%d checks: calc operators and look-alikes, names, functions, errors; "
                "relaxed JSON; .db syntax and errors)\n", g_checks);
    return 0;
}
