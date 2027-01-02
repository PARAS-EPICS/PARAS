// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file StreamProtocolTest.cpp
 * @brief StreamProtocolTest: DeviceSupport/StreamProtocol (no I/O): protocol
 *        files (settings, variables, arguments, handlers, errors), output
 *        formatting and input scanning for each conversion and flag, messages
 *        with checksums.
 *
 * Expected values follow EPICS StreamDevice 2.8.
 */
#include "StreamProtocol.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

using namespace paras::stream;

static int g_checks = 0, g_failures = 0;
#define CHECK(cond) do { ++g_checks; if(!(cond)) { ++g_failures; \
    std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while(0)

static const char* kDanfysik = R"PROTO(
# Danfysik System 8000, as in EPICS facility protocol files
Terminator = CR;
InTerminator = LF CR;
ReplyTimeout = 500;
FULL = 1000000;

getCurrent  { out "AD 8"; in "%d"; }
setCurrent  { out "WA %06d"; @init { out "RA"; in "%d"; } }
getSetpoint { out "RA"; in "%d"; }
power       { out "%{F|N}"; }
getStatus   { ReplyTimeout = 1000; out "S1"; in "%{!|.}%*s"; }
reset       { out "RS"; wait 100; }
address     { out "ADR $1"; }
scaled      { out "WA %0$1d"; }
info        { out "VER"; in "%s"; @mismatch { out "ERR"; } }
loose       { ExtraInput = Ignore; out "AD 2"; in "%d"; }
sum         { Terminator = ""; out STX "P%03d" ETX "%<xor>"; in ACK "%0<sum8>"; }
)PROTO";

static Protocol build(const ProtocolFile& f, const std::string& name, const std::vector<std::string>& args = {})
{
    Protocol p;
    std::string e;
    if(!f.build(name, args, p, e))
        std::printf("  build %s: %s\n", name.c_str(), e.c_str());
    return p;
}

/** @brief Checks: file. */
static void fileTests()
{
    ProtocolFile f;
    std::string e;
    CHECK(f.parse(kDanfysik, e));
    CHECK(f.names().size() == 11);
    Protocol p = build(f, "getCurrent");
    CHECK(p.body.size() == 2 && p.body[0].op == Command::Out && p.body[1].op == Command::In);
    CHECK(p.settings.outTerminator == "\r" && p.settings.inTerminator == "\n\r" && p.settings.replyTimeoutMs == 500);
    CHECK(p.body[0].items.size() == 1 && p.body[0].items[0].text == "AD 8");
    CHECK(p.body[1].items[0].isFormat && p.body[1].items[0].format.conversion == 'd');
    p = build(f, "setCurrent");
    CHECK(p.onInit.size() == 2 && p.body[0].items[1].format.zero && p.body[0].items[1].format.width == 6);
    p = build(f, "getStatus");
    CHECK(p.settings.replyTimeoutMs == 1000 && p.body[1].items[0].format.choices.size() == 2);
    CHECK(p.body[1].items[1].format.skip);
    p = build(f, "reset");
    CHECK(p.body.size() == 2 && p.body[1].op == Command::Wait && p.body[1].milliseconds == 100);
    p = build(f, "address", { "7" });
    CHECK(p.body[0].items[0].text == "ADR 7");
    std::string err;
    Protocol q;
    CHECK(!f.build("address", {}, q, err) && err.find("$1") != std::string::npos);
    p = build(f, "scaled", { "6" });
    CHECK(p.body[0].items[1].format.width == 6 && p.body[0].items[1].format.zero);
    p = build(f, "info");
    CHECK(p.onMismatch.size() == 1);
    p = build(f, "loose");
    CHECK(!p.settings.extraInputError);
    CHECK(!f.build("nosuch", {}, q, err));

    /* Variables, ${name}, \$, constants, byte numbers, escapes. */
    CHECK(f.parse("V = \"ab\";\nW = 5;\np { out \"$V-${W}-\\$V\" CR 0x41 10 \"\\x42\\101\\e\\t\"; }", e));
    p = build(f, "p");
    CHECK(p.body[0].items.size() == 1 && p.body[0].items[0].text == std::string("ab-5-$V\rA\nBA\x1b\t"));
    /* \$1 inside quotes is an argument, as in StreamDevice (SYS9100.proto:
     * out "AD \$1"; in "\$1 %f"). */
    CHECK(f.parse("getAD { out \"AD \\$1\"; in \"\\$1 %f\"; }", e));
    p = build(f, "getAD", { "0" });
    CHECK(p.body[0].items[0].text == "AD 0" && p.body[1].items[0].text == "0 ");
    CHECK(!f.build("getAD", {}, q, err) && err.find("$1") != std::string::npos);
    CHECK(f.parse("p { out \"%%d\"; }", e) && build(f, "p").body[0].items[0].text == "%d");

    /* Errors, each with a message. */
    const char* bad[] = {
        "p { out \"x\" }",                       // missing ';'
        "p { out \"x;",                           // unterminated
        "p { bogus \"x\"; }",                     // unknown command
        "p { out \"%q\"; }",                      // unknown conversion
        "p { out \"%(A)d\"; }",                   // redirection not supported
        "p { out \"%{a|b\"; }",                   // enum without }
        "p { out \"%<nosum>\"; }",                // unknown checksum
        "p { in \"%[a-z\"; }",                    // character set without ]
        "p { out \"%[a-z]\"; }",                  // character set on output
        "p { in \"%/x/\"; }",                     // regex not supported
        "p { out \"%*d\"; }",                     // * on output
        "p { wait x; }",                          // wait needs a number
        "p { @bogus { out \"x\"; } }",            // unknown handler
        "p { @init { @init { out \"x\"; }; } }",  // nested handler
        "p { ReplyTimeout = abc; out \"x\"; }",   // bad setting
        "p { Bogus = 1; out \"x\"; }",            // unknown local setting
        "p { exec \"ls\"; }",                     // exec refused
        "p { }",                                  // empty
        "p { out FOO; }",                         // unknown constant
        "p { out 300; }",                         // byte out of range
        "p { out \"\\x\"; }",                     // \x without digits
        "p { out \"%\"; }",                       // format at the end
        "p { disconnect 5; }",                    // disconnect takes nothing
        "p { out $X; }",                          // unknown variable
        "p { out \"${X\"; }",                     // unterminated ${
        "ExtraInput = Maybe;",                    // bad global setting
    };
    for(const char* b : bad)
    {
        ProtocolFile g;
        bool ok = g.parse(b, e);
        if(ok)
        {
            Protocol r;
            ok = g.build("p", {}, r, e);
        }
        CHECK(!ok && !e.empty());
        if(ok)
            std::printf("  accepted: %s\n", b);
    }
    CHECK(!f.parse("p { out \"a\"; } p { out \"b\"; }", e));   // twice
    CHECK(!f.parse("@x", e) && !f.parse("p", e) && !f.parse("p {", e));
    CHECK(f.parse("p { event(1) 50; connect 100; disconnect; ExtraInput = Ignore; MaxInput = 10; Separator = \",\"; "
                  "LockTimeout = 1; WriteTimeout = 2; ReadTimeout = 3; PollPeriod = 4; out \"x\"; }", e));
    p = build(f, "p");
    CHECK(p.body.size() == 4 && p.body[0].op == Command::Event && p.body[1].op == Command::Connect &&
          p.body[2].op == Command::Disconnect && p.settings.maxInput == 10 && p.settings.separator == ",");
    CHECK(p.settings.lockTimeoutMs == 1 && p.settings.writeTimeoutMs == 2 && p.settings.readTimeoutMs == 3 &&
          p.settings.pollPeriodMs == 4);
    /* Files and STREAM_PROTOCOL_PATH. */
    CHECK(!f.load("/nonexistent.proto", e));
    std::ofstream("/tmp/paras_stream_test.proto") << kDanfysik;
    CHECK(f.load("/tmp/paras_stream_test.proto", e));
    ::setenv("STREAM_PROTOCOL_PATH", "/nonexistent:/tmp", 1);
    CHECK(findProtocolFile("paras_stream_test.proto") == "/tmp/paras_stream_test.proto");
    CHECK(findProtocolFile("nosuch.proto").empty() && findProtocolFile("").empty());
    CHECK(findProtocolFile("/tmp/paras_stream_test.proto") == "/tmp/paras_stream_test.proto");
    ::unsetenv("STREAM_PROTOCOL_PATH");
}

/** @brief An output format parsed from `spec`. */
static Format fmt(const std::string& spec)
{
    ProtocolFile f;
    std::string e;
    f.parse("p { out \"" + spec + "\"; }", e);
    Protocol p;
    f.build("p", {}, p, e);
    return p.body.empty() ? Format() : p.body[0].items[0].format;
}

/** @brief An input format parsed from `spec`. */
static Format infmt(const std::string& spec)
{
    ProtocolFile f;
    std::string e;
    f.parse("p { in \"" + spec + "\"; }", e);
    Protocol p;
    f.build("p", {}, p, e);
    return p.body.empty() ? Format() : p.body[0].items[0].format;
}

static std::string out(const std::string& spec, long long i, double d = 0, const std::string& t = "", bool text = false)
{
    Value v;
    v.integer = i;
    v.number = d;
    v.text = t;
    v.isText = text;
    std::string s, e;
    if(!formatValue(fmt(spec), v, s, e))
        return "ERR";
    return s;
}

/** @brief Checks: output. */
static void outputTests()
{
    CHECK(out("%d", -12) == "-12" && out("%06d", 42) == "000042" && out("%+d", 5) == "+5" && out("%-4d|", 5) == "5   ");
    CHECK(out("% d", 5) == " 5" && out("%i", 7) == "7" && out("%u", 7) == "7");
    CHECK(out("%x", 255) == "ff" && out("%X", 255) == "FF" && out("%#x", 255) == "0xff" && out("%o", 8) == "10");
    CHECK(out("%.3f", 0, 1.23456) == "1.235" && out("%e", 0, 1500) == "1.500000e+03" && out("%g", 0, 0.5) == "0.5");
    CHECK(out("%E", 0, 1500) == "1.500000E+03" && out("%G", 0, 1e-10) == "1E-10");
    CHECK(out("%b", 5) == "101" && out("%08b", 5) == "00000101" && out("%-6b|", 5) == "101   " && out("%b", 0) == "0");
    CHECK(out("%c", 65) == "A" && out("%c", 0, 0, "Q", true) == "Q");
    CHECK(out("%s", 0, 0, "hello", true) == "hello" && out("%.3s", 0, 0, "hello", true) == "hel");
    CHECK(out("%8s", 0, 0, "ab", true) == "      ab" && out("%-4s|", 0, 0, "ab", true) == "ab  ");
    CHECK(out("%s", 0, 2.5) == "2.5");
    CHECK(out("%2r", 0x4142) == "AB" && out("%#2r", 0x4142) == "BA" && out("%r", 0x41) == "A" && out("%9r", 1) == "ERR");
    CHECK(out("%{OFF|ON}", 1) == "ON" && out("%{OFF|ON}", 2) == "ERR");
    CHECK(out("%{low=10|high=20}", 20) == "high" && out("%{low=10|high=20}", 1) == "ERR");
    CHECK(out("%{a\\|b|c}", 0) == "a|b");
    CHECK(out("%<sum>", 1) == "ERR");   // checksums only inside messages
}

/**
 * @brief Read `input` with format `spec`.
 *
 * @return true when it matched
 */
static bool in(const std::string& spec, const std::string& input, Value& v, std::size_t& pos)
{
    std::string e;
    pos = 0;
    v = Value();
    return scanValue(infmt(spec), input, pos, v, e);
}

/** @brief Checks: input. */
static void inputTests()
{
    Value v;
    std::size_t p;
    CHECK(in("%d", "  -42rest", v, p) && v.integer == -42 && p == 5);
    CHECK(in("%d", "+7", v, p) && v.integer == 7);
    CHECK(!in("%d", "abc", v, p) && !in("%d", "", v, p) && !in("%d", "-", v, p));
    CHECK(in("%3d", "12345", v, p) && v.integer == 123 && p == 3);
    CHECK(in("%i", "0x1F", v, p) && v.integer == 31 && in("%i", "010", v, p) && v.integer == 8);
    CHECK(in("%u", "17", v, p) && v.integer == 17 && !in("%u", "-1", v, p));
    CHECK(in("%x", "ff", v, p) && v.integer == 255 && in("%X", "0x1A", v, p) && v.integer == 26);
    CHECK(in("%o", "17", v, p) && v.integer == 15 && in("%b", "1011", v, p) && v.integer == 11);
    CHECK(!in("%b", "2", v, p) && !in("%x", "-f", v, p));
    CHECK(in("%f", "3.25V", v, p) && v.number == 3.25 && p == 4);
    CHECK(in("%e", "1.5e3", v, p) && v.number == 1500 && in("%g", " -0.5", v, p) && v.number == -0.5);
    CHECK(in("%4f", "1.2345", v, p) && v.number == 1.23 && !in("%f", "x", v, p));
    CHECK(in("%s", "  word next", v, p) && v.text == "word" && v.isText && p == 6);
    CHECK(!in("%s", "   ", v, p) && in("%3s", "abcdef", v, p) && v.text == "abc");
    CHECK(in("%c", "xyz", v, p) && v.text == "x" && v.integer == 'x' && in("%3c", "a b", v, p) && v.text == "a b");
    CHECK(!in("%3c", "ab", v, p));
    CHECK(in("%{OFF|ON}", "ON", v, p) && v.integer == 1 && !in("%{OFF|ON}", "MAYBE", v, p));
    CHECK(in("%{A|AB}", "ABC", v, p) && v.integer == 1 && p == 2);   // the longest choice
    CHECK(in("%{low=10|high=20}", "high", v, p) && v.integer == 20);
    CHECK(in("%2r", "AB", v, p) && v.integer == 0x4142 && in("%#2r", "AB", v, p) && v.integer == 0x4241);
    CHECK(!in("%2r", "A", v, p) && !in("%9r", "123456789", v, p));
    CHECK(in("%*d", "12", v, p) && v.integer == 0 && p == 2);       // skipped: not stored
    CHECK(in("%?d", "x", v, p) && v.integer == 0 && p == 0);         // optional: absent
    CHECK(in("%?d", "9", v, p) && v.integer == 9);
    CHECK(!in("%d", "99999999999999999999", v, p));
    CHECK(in("%[^\\r]", "PARAS SIM 1.0\rX", v, p) && v.text == "PARAS SIM 1.0" && p == 13);
    CHECK(in("%[A-Z0-9]", "AB12cd", v, p) && v.text == "AB12" && in("%[]a]", "]a]b", v, p) && v.text == "]a]");
    CHECK(!in("%[0-9]", "x1", v, p) && in("%?[0-9]", "x", v, p) && p == 0);
    CHECK(in("%3[a-z]", "abcdef", v, p) && v.text == "abc" && in("%[ -]", "- -x", v, p) && v.text == "- -");
}

/** @brief Checks: message. */
static void messageTests()
{
    ProtocolFile f;
    std::string e;
    CHECK(f.parse(kDanfysik, e));
    Value v;
    bool stored;
    Protocol p = build(f, "getCurrent");
    CHECK(matchMessage(p.body[1].items, "123456", true, v, stored, e) && stored && v.integer == 123456);
    CHECK(!matchMessage(p.body[1].items, "123456 extra", true, v, stored, e) && e.find("extra input") != std::string::npos);
    CHECK(matchMessage(p.body[1].items, "123456 extra", false, v, stored, e));
    p = build(f, "getStatus");
    CHECK(matchMessage(p.body[1].items, "!.!...", true, v, stored, e) && stored && v.integer == 0);
    CHECK(matchMessage(p.body[1].items, "..!!..", true, v, stored, e) && v.integer == 1);
    CHECK(!matchMessage(p.body[1].items, "x.", true, v, stored, e));
    p = build(f, "setCurrent");
    Value w;
    w.integer = 4200;
    std::string msg;
    CHECK(buildMessage(p.body[0].items, w, msg, e) && msg == "WA 004200");
    p = build(f, "power");
    w.integer = 1;
    CHECK(buildMessage(p.body[0].items, w, msg, e) && msg == "N");
    w.integer = 3;
    CHECK(!buildMessage(p.body[0].items, w, msg, e));
    /* Checksums: out with xor (binary), in with sum8 as hex text. */
    p = build(f, "sum");
    w.integer = 7;
    CHECK(buildMessage(p.body[0].items, w, msg, e));
    char x = 0;
    for(char c : std::string("\x02P007\x03"))
        x ^= c;
    CHECK(msg == std::string("\x02P007\x03") + x);
    CHECK(matchMessage(p.body[1].items, "\x06" "06", true, v, stored, e) && !stored);
    CHECK(!matchMessage(p.body[1].items, "\x06" "07", true, v, stored, e) && e.find("checksum") != std::string::npos);
    CHECK(!matchMessage(p.body[1].items, "\x15", true, v, stored, e));
    /* Literal text around formats; a mismatch names the position. */
    CHECK(f.parse("p { in \"I=%f A\"; }", e));
    p = build(f, "p");
    CHECK(matchMessage(p.body[0].items, "I=1.5 A", true, v, stored, e) && v.number == 1.5);
    CHECK(!matchMessage(p.body[0].items, "U=1.5 A", true, v, stored, e) && e.find("position 0") != std::string::npos);
    CHECK(!matchMessage(p.body[0].items, "I=1.5 V", true, v, stored, e));
    /* Every checksum, against known values for "123456789". */
    struct { const char* name; uint32_t want; } sums[] = {
        { "sum", 0xDD }, { "sum8", 0xDD }, { "sum16", 0x01DD }, { "sum32", 0x01DD }, { "xor", 0x31 },
        { "xor8", 0x31 }, { "nsum", 0x22 }, { "notsum", 0x22 }, { "negsum", 0x23 }, { "-sum", 0x23 },
        { "crc8", 0xF4 }, { "ccitt16", 0x29B1 }, { "crc16", 0xBB3D }, { "modbus", 0x374B }, { "lrc", 0x23 } };
    for(const auto& s : sums)
    {
        uint32_t sum;
        int bytes;
        CHECK(checksum(s.name, "123456789", sum, bytes) && sum == s.want);
        if(sum != s.want)
            std::printf("  %s = 0x%X\n", s.name, sum);
    }
    uint32_t sum;
    int bytes;
    CHECK(checksum("hexlrc", "0102", sum, bytes) && sum == 0xFD);
    CHECK(!checksum("md5", "x", sum, bytes));
    CHECK(printable(std::string("a\r\n\t\\\x01\x7f")) == "a\\r\\n\\t\\\\\\x01\\x7F");
}

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    fileTests();
    outputTests();
    inputTests();
    messageTests();
    if(g_failures)
    {
        std::printf("StreamProtocolTest: FAIL (%d of %d checks)\n", g_failures, g_checks);
        return 1;
    }
    std::printf("StreamProtocolTest: PASS (%d checks: protocol files, settings, variables, arguments, handlers, "
                "errors; every conversion and flag on output and input; messages, checksums)\n", g_checks);
    return 0;
}
