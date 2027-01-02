// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file CADbrTest.cpp
 * @brief Unit tests for CA/CADbr: DBR layouts, encoding of every readable type,
 *        conversions, saturation and put decoding.
 *
 * The layout check re-declares the db_access.h structs below and compares
 * the encoder's offsets with the compiler's offsetof/sizeof, so the table in
 * CADbr.cpp is verified independently of hand arithmetic. Golden buffers
 * captured from EPICS Base itself are the remaining check (see docs).
 */
#include "CA/CADbr.h"
#include "CA/CAWire.h"

#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace paras::ca;

static int failures = 0;
#define CHECK(cond) do { if(!(cond)) { ++failures; \
    std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while(0)

// ---- db_access.h struct replicas ----
namespace dba {
typedef int16_t  i16; typedef uint16_t u16; typedef int32_t i32;
typedef uint8_t  u8;  typedef float f32;    typedef double f64;
/**
 * @brief Replica of db_access.h epicsTimeStamp, to check the DBR byte layout.
 */
struct ts { uint32_t sec; uint32_t nsec; };
#define STS i16 status; i16 severity
/**
 * @brief Replica of db_access.h struct dbr_sts_string, to check the DBR byte
 *        layout.
 */
struct sts_string { STS; char value[40]; };
/**
 * @brief Replica of db_access.h struct dbr_sts_short, to check the DBR byte
 *        layout.
 */
struct sts_short  { STS; i16 value; };
/**
 * @brief Replica of db_access.h struct dbr_sts_float, to check the DBR byte
 *        layout.
 */
struct sts_float  { STS; f32 value; };
/**
 * @brief Replica of db_access.h struct dbr_sts_enum, to check the DBR byte
 *        layout.
 */
struct sts_enum   { STS; u16 value; };
/**
 * @brief Replica of db_access.h struct dbr_sts_char, to check the DBR byte
 *        layout.
 */
struct sts_char   { STS; u8 RISC_pad; u8 value; };
/**
 * @brief Replica of db_access.h struct dbr_sts_long, to check the DBR byte
 *        layout.
 */
struct sts_long   { STS; i32 value; };
/**
 * @brief Replica of db_access.h struct dbr_sts_double, to check the DBR byte
 *        layout.
 */
struct sts_double { STS; i32 RISC_pad; f64 value; };
/**
 * @brief Replica of db_access.h struct dbr_time_string, to check the DBR byte
 *        layout.
 */
struct time_string { STS; ts stamp; char value[40]; };
/**
 * @brief Replica of db_access.h struct dbr_time_short, to check the DBR byte
 *        layout.
 */
struct time_short  { STS; ts stamp; i16 RISC_pad; i16 value; };
/**
 * @brief Replica of db_access.h struct dbr_time_float, to check the DBR byte
 *        layout.
 */
struct time_float  { STS; ts stamp; f32 value; };
/**
 * @brief Replica of db_access.h struct dbr_time_enum, to check the DBR byte
 *        layout.
 */
struct time_enum   { STS; ts stamp; i16 RISC_pad; u16 value; };
/**
 * @brief Replica of db_access.h struct dbr_time_char, to check the DBR byte
 *        layout.
 */
struct time_char   { STS; ts stamp; i16 RISC_pad0; u8 RISC_pad1; u8 value; };
/**
 * @brief Replica of db_access.h struct dbr_time_long, to check the DBR byte
 *        layout.
 */
struct time_long   { STS; ts stamp; i32 value; };
/**
 * @brief Replica of db_access.h struct dbr_time_double, to check the DBR byte
 *        layout.
 */
struct time_double { STS; ts stamp; i32 RISC_pad; f64 value; };
#define LIM6(T) T udl, ldl, ual, uwl, lwl, lal
#define LIM8(T) LIM6(T); T ucl, lcl
/**
 * @brief Replica of db_access.h struct dbr_gr_short, to check the DBR byte
 *        layout.
 */
struct gr_short  { STS; char units[8]; LIM6(i16); i16 value; };
/**
 * @brief Replica of db_access.h struct dbr_gr_float, to check the DBR byte
 *        layout.
 */
struct gr_float  { STS; i16 precision; i16 RISC_pad0; char units[8]; LIM6(f32); f32 value; };
/**
 * @brief Replica of db_access.h struct dbr_gr_enum, to check the DBR byte
 *        layout.
 */
struct gr_enum   { STS; i16 no_str; char strs[16][26]; u16 value; };
/**
 * @brief Replica of db_access.h struct dbr_gr_char, to check the DBR byte
 *        layout.
 */
struct gr_char   { STS; char units[8]; LIM6(u8); u8 RISC_pad; u8 value; };
/**
 * @brief Replica of db_access.h struct dbr_gr_long, to check the DBR byte
 *        layout.
 */
struct gr_long   { STS; char units[8]; LIM6(i32); i32 value; };
/**
 * @brief Replica of db_access.h struct dbr_gr_double, to check the DBR byte
 *        layout.
 */
struct gr_double { STS; i16 precision; i16 RISC_pad0; char units[8]; LIM6(f64); f64 value; };
/**
 * @brief Replica of db_access.h struct dbr_ctrl_short, to check the DBR byte
 *        layout.
 */
struct ctrl_short  { STS; char units[8]; LIM8(i16); i16 value; };
/**
 * @brief Replica of db_access.h struct dbr_ctrl_float, to check the DBR byte
 *        layout.
 */
struct ctrl_float  { STS; i16 precision; i16 RISC_pad; char units[8]; LIM8(f32); f32 value; };
/**
 * @brief Replica of db_access.h struct dbr_ctrl_char, to check the DBR byte
 *        layout.
 */
struct ctrl_char   { STS; char units[8]; LIM8(u8); u8 RISC_pad; u8 value; };
/**
 * @brief Replica of db_access.h struct dbr_ctrl_long, to check the DBR byte
 *        layout.
 */
struct ctrl_long   { STS; char units[8]; LIM8(i32); i32 value; };
/**
 * @brief Replica of db_access.h struct dbr_ctrl_double, to check the DBR byte
 *        layout.
 */
struct ctrl_double { STS; i16 precision; i16 RISC_pad0; char units[8]; LIM8(f64); f64 value; };
/**
 * @brief Replica of db_access.h struct dbr_stsack_string, to check the DBR byte
 *        layout.
 */
struct stsack_string { u16 status; u16 severity; u16 ackt; u16 acks; char value[40]; };
#undef STS
}

/**
 * @brief Replica of db_access.h struct dbr_LayoutRow, to check the DBR byte
 *        layout.
 */
struct LayoutRow { uint16_t type; std::size_t offset; std::size_t size; };
#define ROW(T, S) { T, offsetof(dba::S, value), sizeof(dba::S) }

/** @brief Checks: layouts against structs. */
static void testLayoutsAgainstStructs()
{
    const LayoutRow rows[] = {
        { DBR_STRING, 0, 40 }, { DBR_SHORT, 0, 2 }, { DBR_FLOAT, 0, 4 }, { DBR_ENUM, 0, 2 },
        { DBR_CHAR, 0, 1 },    { DBR_LONG, 0, 4 },  { DBR_DOUBLE, 0, 8 },
        ROW(DBR_STS_STRING, sts_string), ROW(DBR_STS_SHORT, sts_short),
        ROW(DBR_STS_FLOAT, sts_float),   ROW(DBR_STS_ENUM, sts_enum),
        ROW(DBR_STS_CHAR, sts_char),     ROW(DBR_STS_LONG, sts_long),
        ROW(DBR_STS_DOUBLE, sts_double),
        ROW(DBR_TIME_STRING, time_string), ROW(DBR_TIME_SHORT, time_short),
        ROW(DBR_TIME_FLOAT, time_float),   ROW(DBR_TIME_ENUM, time_enum),
        ROW(DBR_TIME_CHAR, time_char),     ROW(DBR_TIME_LONG, time_long),
        ROW(DBR_TIME_DOUBLE, time_double),
        ROW(DBR_GR_STRING, sts_string),  ROW(DBR_GR_SHORT, gr_short),
        ROW(DBR_GR_FLOAT, gr_float),     ROW(DBR_GR_ENUM, gr_enum),
        ROW(DBR_GR_CHAR, gr_char),       ROW(DBR_GR_LONG, gr_long),
        ROW(DBR_GR_DOUBLE, gr_double),
        ROW(DBR_CTRL_STRING, sts_string), ROW(DBR_CTRL_SHORT, ctrl_short),
        ROW(DBR_CTRL_FLOAT, ctrl_float),  ROW(DBR_CTRL_ENUM, gr_enum),
        ROW(DBR_CTRL_CHAR, ctrl_char),    ROW(DBR_CTRL_LONG, ctrl_long),
        ROW(DBR_CTRL_DOUBLE, ctrl_double),
        ROW(DBR_STSACK_STRING, stsack_string),
    };
    for(std::size_t i = 0; i < sizeof rows / sizeof rows[0]; ++i)
    {
        const LayoutRow& r = rows[i];
        if(dbrValueOffset(r.type) != r.offset)
        {
            ++failures;
            std::printf("FAIL layout: DBR %u offset %u, struct says %zu\n",
                        r.type, dbrValueOffset(r.type), r.offset);
        }
        /* One element padded to 8 equals the struct size padded to 8. */
        if(dbrPayloadSize(r.type, 1) != pad8(static_cast<uint32_t>(r.size)))
        {
            ++failures;
            std::printf("FAIL size: DBR %u payload %u, struct %zu\n",
                        r.type, dbrPayloadSize(r.type, 1), r.size);
        }
    }
    CHECK(dbrElementSize(DBR_CTRL_FLOAT) == 4);   // the spec's table says 2
    CHECK(dbrValueOffset(DBR_CLASS_NAME) == 0 && dbrElementSize(DBR_CLASS_NAME) == 40);
    CHECK(dbrPayloadSize(DBR_DOUBLE, 0) == 0);
    CHECK(dbrPayloadSize(DBR_CHAR, 3) == 8);
    CHECK(dbrPayloadSize(DBR_TIME_DOUBLE, 1000) == 16 + 8000);
}

/** @brief A DOUBLE source with value, alarm, time and every limit set. */
static DbrSource analog()
{
    DbrSource s;
    s.nativeType = DBR_DOUBLE;
    s.numbers.push_back(3.14159);
    s.status = 3;          // HIHI
    s.severity = 2;        // MAJOR
    s.secPastEpoch = 1000;
    s.nsec = 500;
    s.units = "mm";
    s.precision = 2;
    s.upperDisplay = 10;  s.lowerDisplay = -10;
    s.upperAlarm = 9;     s.upperWarning = 8;
    s.lowerWarning = -8;  s.lowerAlarm = -9;
    s.upperControl = 5;   s.lowerControl = -5;
    return s;
}

/** @brief Checks: time double. */
static void testTimeDouble()
{
    const DbrSource s = analog();
    std::vector<uint8_t> out(dbrPayloadSize(DBR_TIME_DOUBLE, 1), 0xEE);
    CHECK(out.size() == 24);
    CHECK(encodeDbr(DBR_TIME_DOUBLE, s, 1, &out[0]) == ECA_NORMAL);
    CHECK(load16(&out[0]) == 3 && load16(&out[2]) == 2);
    CHECK(load32(&out[4]) == 1000 && load32(&out[8]) == 500);
    CHECK(load32(&out[12]) == 0);                     // RISC_pad zeroed
    CHECK(loadDouble(&out[16]) == 3.14159);
}

/** @brief Checks: CTRL double. */
static void testCtrlDouble()
{
    const DbrSource s = analog();
    std::vector<uint8_t> out(dbrPayloadSize(DBR_CTRL_DOUBLE, 1));
    CHECK(encodeDbr(DBR_CTRL_DOUBLE, s, 1, &out[0]) == ECA_NORMAL);
    CHECK(load16(&out[4]) == 2);                       // precision
    CHECK(std::strcmp(reinterpret_cast<char*>(&out[8]), "mm") == 0);
    const double expect[8] = { 10, -10, 9, 8, -8, -9, 5, -5 };
    for(int i = 0; i < 8; ++i)
        CHECK(loadDouble(&out[16 + 8 * i]) == expect[i]);
    CHECK(loadDouble(&out[80]) == 3.14159);
}

/** @brief Checks: GR short and char. */
static void testGrShortAndChar()
{
    DbrSource s = analog();
    s.numbers[0] = 7;
    std::vector<uint8_t> out(dbrPayloadSize(DBR_GR_SHORT, 1));
    CHECK(encodeDbr(DBR_GR_SHORT, s, 1, &out[0]) == ECA_NORMAL);
    CHECK(std::strcmp(reinterpret_cast<char*>(&out[4]), "mm") == 0);
    CHECK(static_cast<int16_t>(load16(&out[12])) == 10);
    CHECK(static_cast<int16_t>(load16(&out[22])) == -9);
    CHECK(load16(&out[24]) == 7);

    out.assign(dbrPayloadSize(DBR_CTRL_CHAR, 1), 0);
    CHECK(encodeDbr(DBR_CTRL_CHAR, s, 1, &out[0]) == ECA_NORMAL);
    CHECK(out[12] == 10 && out[13] == 0);              // -10 saturates to 0 (unsigned)
    CHECK(out[18] == 5 && out[20] == 0 && out[21] == 7);
}

/** @brief Checks: enum. */
static void testEnum()
{
    DbrSource s;
    s.nativeType = DBR_ENUM;
    s.numbers.push_back(1);
    s.enumStrings.push_back("OFF");
    s.enumStrings.push_back("ON");
    std::vector<uint8_t> out(dbrPayloadSize(DBR_GR_ENUM, 1));
    CHECK(encodeDbr(DBR_GR_ENUM, s, 1, &out[0]) == ECA_NORMAL);
    CHECK(load16(&out[4]) == 2);
    CHECK(std::strcmp(reinterpret_cast<char*>(&out[6]), "OFF") == 0);
    CHECK(std::strcmp(reinterpret_cast<char*>(&out[6 + 26]), "ON") == 0);
    CHECK(load16(&out[422]) == 1);

    out.assign(dbrPayloadSize(DBR_STRING, 1), 0);
    CHECK(encodeDbr(DBR_STRING, s, 1, &out[0]) == ECA_NORMAL);
    CHECK(std::strcmp(reinterpret_cast<char*>(&out[0]), "ON") == 0);

    s.numbers[0] = 5;   // no state string: index as text
    CHECK(encodeDbr(DBR_STRING, s, 1, &out[0]) == ECA_NORMAL);
    CHECK(std::strcmp(reinterpret_cast<char*>(&out[0]), "5") == 0);

    for(int i = 0; i < 20; ++i)   // more than 16 states: 16 are sent
        s.enumStrings.push_back("X");
    out.assign(dbrPayloadSize(DBR_CTRL_ENUM, 1), 0);
    CHECK(encodeDbr(DBR_CTRL_ENUM, s, 1, &out[0]) == ECA_NORMAL);
    CHECK(load16(&out[4]) == 16);
}

/** @brief Checks: string conversions. */
static void testStringConversions()
{
    DbrSource s = analog();
    std::vector<uint8_t> out(dbrPayloadSize(DBR_STRING, 1));
    CHECK(encodeDbr(DBR_STRING, s, 1, &out[0]) == ECA_NORMAL);
    CHECK(std::strcmp(reinterpret_cast<char*>(&out[0]), "3.14") == 0);

    DbrSource t;
    t.nativeType = DBR_STRING;
    t.strings.push_back(" 1.5 ");
    out.assign(dbrPayloadSize(DBR_DOUBLE, 1), 0);
    CHECK(encodeDbr(DBR_DOUBLE, t, 1, &out[0]) == ECA_NORMAL);
    CHECK(loadDouble(&out[0]) == 1.5);
    t.strings[0] = "";
    CHECK(encodeDbr(DBR_DOUBLE, t, 1, &out[0]) == ECA_NORMAL && loadDouble(&out[0]) == 0.0);
    t.strings[0] = "1.5x";   // trailing garbage
    CHECK(encodeDbr(DBR_DOUBLE, t, 1, &out[0]) == ECA_NOCONVERT);
    t.strings[0] = "abc";
    CHECK(encodeDbr(DBR_DOUBLE, t, 1, &out[0]) == ECA_NOCONVERT);

    /* Long strings are cut to 39 characters plus NUL. */
    t.strings[0] = std::string(60, 'z');
    out.assign(dbrPayloadSize(DBR_STRING, 1), 0xEE);
    CHECK(encodeDbr(DBR_STRING, t, 1, &out[0]) == ECA_NORMAL);
    CHECK(std::strlen(reinterpret_cast<char*>(&out[0])) == 39);

    CHECK(formatNumber(1e8, DBR_DOUBLE, 2) == "1.00e+08");
    CHECK(formatNumber(2.5, DBR_DOUBLE, -1) == "2.5");
    CHECK(formatNumber(-7.9, DBR_LONG, 3) == "-7");
    CHECK(formatNumber(NAN, DBR_DOUBLE, 2) == "NaN");
    CHECK(formatNumber(-INFINITY, DBR_DOUBLE, 2) == "-Inf");
    CHECK(formatNumber(1.0, DBR_DOUBLE, 40) == "1.00000000000000000");
}

/** @brief Checks: saturation. */
static void testSaturation()
{
    DbrSource s;
    s.nativeType = DBR_DOUBLE;
    s.numbers.push_back(1e9);
    s.numbers.push_back(-1e9);
    s.numbers.push_back(300);
    s.numbers.push_back(-5);
    s.numbers.push_back(NAN);
    s.numbers.push_back(1e40);
    std::vector<uint8_t> out(dbrPayloadSize(DBR_SHORT, 6));
    CHECK(encodeDbr(DBR_SHORT, s, 6, &out[0]) == ECA_NORMAL);
    CHECK(static_cast<int16_t>(load16(&out[0])) == 32767);
    CHECK(static_cast<int16_t>(load16(&out[2])) == -32768);
    CHECK(load16(&out[8]) == 0);                              // NaN -> 0

    out.assign(dbrPayloadSize(DBR_CHAR, 6), 0);
    CHECK(encodeDbr(DBR_CHAR, s, 6, &out[0]) == ECA_NORMAL);
    CHECK(out[2] == 255 && out[3] == 0);

    out.assign(dbrPayloadSize(DBR_LONG, 6), 0);
    CHECK(encodeDbr(DBR_LONG, s, 6, &out[0]) == ECA_NORMAL);
    CHECK(static_cast<int32_t>(load32(&out[0])) == 1000000000);
    CHECK(static_cast<int32_t>(load32(&out[20])) == 2147483647);

    out.assign(dbrPayloadSize(DBR_FLOAT, 6), 0);
    CHECK(encodeDbr(DBR_FLOAT, s, 6, &out[0]) == ECA_NORMAL);
    CHECK(std::isinf(loadFloat(&out[20])));

    out.assign(dbrPayloadSize(DBR_ENUM, 6), 0);
    CHECK(encodeDbr(DBR_ENUM, s, 6, &out[0]) == ECA_NORMAL);
    CHECK(load16(&out[0]) == 65535 && load16(&out[6]) == 0);
}

/** @brief Checks: count and padding. */
static void testCountAndPadding()
{
    DbrSource s;
    s.nativeType = DBR_LONG;
    s.numbers.push_back(1);
    s.numbers.push_back(2);
    /* Ask for 5: elements 3..5 are zero, and so is the padding. */
    std::vector<uint8_t> out(dbrPayloadSize(DBR_LONG, 5), 0xEE);
    CHECK(out.size() == 24);
    CHECK(encodeDbr(DBR_LONG, s, 5, &out[0]) == ECA_NORMAL);
    CHECK(load32(&out[0]) == 1 && load32(&out[4]) == 2);
    for(std::size_t i = 8; i < out.size(); ++i)
        CHECK(out[i] == 0);

    out.assign(dbrPayloadSize(DBR_STS_CHAR, 3), 0xEE);   // 5 + 3 -> 8
    CHECK(out.size() == 8);
    CHECK(encodeDbr(DBR_STS_CHAR, s, 3, &out[0]) == ECA_NORMAL);
    CHECK(out[4] == 0 && out[5] == 1 && out[6] == 2 && out[7] == 0);
}

/** @brief Checks: ack and class. */
static void testAckAndClass()
{
    DbrSource s = analog();
    s.ackt = 1;
    s.acks = 2;
    s.className = "ai";
    std::vector<uint8_t> out(dbrPayloadSize(DBR_STSACK_STRING, 1));
    CHECK(encodeDbr(DBR_STSACK_STRING, s, 1, &out[0]) == ECA_NORMAL);
    CHECK(load16(&out[4]) == 1 && load16(&out[6]) == 2);
    CHECK(std::strcmp(reinterpret_cast<char*>(&out[8]), "3.14") == 0);

    out.assign(dbrPayloadSize(DBR_CLASS_NAME, 1), 0);
    CHECK(encodeDbr(DBR_CLASS_NAME, s, 1, &out[0]) == ECA_NORMAL);
    CHECK(std::strcmp(reinterpret_cast<char*>(&out[0]), "ai") == 0);
}

/** @brief Checks: invalid types. */
static void testInvalidTypes()
{
    DbrSource s = analog();
    uint8_t out[64];
    CHECK(encodeDbr(DBR_PUT_ACKT, s, 1, out) == ECA_BADTYPE);
    CHECK(encodeDbr(39, s, 1, out) == ECA_BADTYPE);
    CHECK(!dbrReadable(DBR_PUT_ACKS) && dbrReadable(DBR_CLASS_NAME));
    CHECK(dbrWritable(DBR_DOUBLE) && dbrWritable(DBR_PUT_ACKT));
    CHECK(!dbrWritable(DBR_STS_DOUBLE) && !dbrWritable(DBR_CLASS_NAME));
    CHECK(dbrBaseType(DBR_PUT_ACKS) == DBR_SHORT && dbrBaseType(DBR_CLASS_NAME) == DBR_STRING);
}

/** @brief Checks: decode put. */
static void testDecodePut()
{
    DbrSource number = analog();
    DbrPut put;
    uint8_t buf[80] = {};

    storeDouble(buf, 1.25);
    storeDouble(buf + 8, -4);
    CHECK(decodePut(DBR_DOUBLE, 2, buf, 16, number, put) == ECA_NORMAL);
    CHECK(put.numbers.size() == 2 && put.numbers[0] == 1.25 && put.numbers[1] == -4);
    CHECK(!put.isString);

    store16(buf, 0xFFFF);   // DBR_SHORT -1
    CHECK(decodePut(DBR_SHORT, 1, buf, 8, number, put) == ECA_NORMAL && put.numbers[0] == -1);
    buf[0] = 200;           // DBR_CHAR is unsigned
    CHECK(decodePut(DBR_CHAR, 1, buf, 8, number, put) == ECA_NORMAL && put.numbers[0] == 200);
    storeFloat(buf, 0.5f);
    CHECK(decodePut(DBR_FLOAT, 1, buf, 8, number, put) == ECA_NORMAL && put.numbers[0] == 0.5);
    store16(buf, 3);
    CHECK(decodePut(DBR_ENUM, 1, buf, 8, number, put) == ECA_NORMAL && put.numbers[0] == 3);
    store32(buf, 0xFFFFFFFE);
    CHECK(decodePut(DBR_LONG, 1, buf, 8, number, put) == ECA_NORMAL && put.numbers[0] == -2);

    std::memset(buf, 0, sizeof buf);
    std::strcpy(reinterpret_cast<char*>(buf), "2.5");
    CHECK(decodePut(DBR_STRING, 1, buf, 40, number, put) == ECA_NORMAL && put.numbers[0] == 2.5);
    std::strcpy(reinterpret_cast<char*>(buf), "x");
    CHECK(decodePut(DBR_STRING, 1, buf, 40, number, put) == ECA_NOCONVERT);

    DbrSource onoff;
    onoff.nativeType = DBR_ENUM;
    onoff.enumStrings.push_back("OFF");
    onoff.enumStrings.push_back("ON");
    std::strcpy(reinterpret_cast<char*>(buf), "ON");
    CHECK(decodePut(DBR_STRING, 1, buf, 40, onoff, put) == ECA_NORMAL && put.numbers[0] == 1);
    std::strcpy(reinterpret_cast<char*>(buf), "0");
    CHECK(decodePut(DBR_STRING, 1, buf, 40, onoff, put) == ECA_NORMAL && put.numbers[0] == 0);
    std::strcpy(reinterpret_cast<char*>(buf), "MAYBE");
    CHECK(decodePut(DBR_STRING, 1, buf, 40, onoff, put) == ECA_NOCONVERT);

    DbrSource text;
    text.nativeType = DBR_STRING;
    std::strcpy(reinterpret_cast<char*>(buf), "hello");
    CHECK(decodePut(DBR_STRING, 1, buf, 40, text, put) == ECA_NORMAL);
    CHECK(put.isString && put.strings[0] == "hello");
    std::memset(buf, 'q', 40);   // no NUL inside the element: all 40 kept
    CHECK(decodePut(DBR_STRING, 1, buf, 40, text, put) == ECA_NORMAL && put.strings[0].size() == 40);
    store32(buf, 42);
    CHECK(decodePut(DBR_LONG, 1, buf, 8, text, put) == ECA_NORMAL && put.strings[0] == "42");

    /* libca (caput) sends one DBR_STRING as text + NUL padded to 8 bytes. */
    std::memset(buf, 0, sizeof buf);
    std::strcpy(reinterpret_cast<char*>(buf), "10");
    CHECK(decodePut(DBR_STRING, 1, buf, 8, number, put) == ECA_NORMAL && put.numbers[0] == 10);
    std::strcpy(reinterpret_cast<char*>(buf), "ON");
    CHECK(decodePut(DBR_STRING, 1, buf, 8, onoff, put) == ECA_NORMAL && put.numbers[0] == 1);
    std::strcpy(reinterpret_cast<char*>(buf), "-12.75e1");
    CHECK(decodePut(DBR_STRING, 1, buf, 16, number, put) == ECA_NORMAL && put.numbers[0] == -127.5);
    std::memset(buf, 'k', 8);   /* no NUL inside a short payload: the 8 bytes */
    CHECK(decodePut(DBR_STRING, 1, buf, 8, text, put) == ECA_NORMAL && put.strings[0] == "kkkkkkkk");
    CHECK(decodePut(DBR_STRING, 1, buf, 0, text, put) == ECA_BADCOUNT);
    /* Two strings: the first is a full 40-byte element, the last may be short. */
    std::memset(buf, 0, sizeof buf);
    std::strcpy(reinterpret_cast<char*>(buf), "a");
    std::strcpy(reinterpret_cast<char*>(buf) + 40, "b");
    CHECK(decodePut(DBR_STRING, 2, buf, 48, text, put) == ECA_NORMAL &&
          put.strings.size() == 2 && put.strings[1] == "b");
    CHECK(decodePut(DBR_STRING, 2, buf, 40, text, put) == ECA_BADCOUNT);

    CHECK(decodePut(DBR_DOUBLE, 0, buf, 8, number, put) == ECA_BADCOUNT);
    CHECK(decodePut(DBR_DOUBLE, 2, buf, 8, number, put) == ECA_BADCOUNT);
    CHECK(decodePut(DBR_STS_DOUBLE, 1, buf, 16, number, put) == ECA_BADTYPE);
    store16(buf, 1);
    CHECK(decodePut(DBR_PUT_ACKT, 1, buf, 8, number, put) == ECA_NORMAL && put.numbers[0] == 1);
}

/**
 * @brief Client decoding: decodeDbr(encodeDbr(x)) == x for every readable type.
 */
static void testDecodeRoundTrip()
{
    int checked = 0;
    for(uint16_t type = 0; type <= DBR_CLASS_NAME; ++type)
    {
        if(!dbrReadable(type))
            continue;
        const uint16_t base = dbrBaseType(type);
        const unsigned fam = type / 7;
        DbrSource src;
        src.nativeType = (type == DBR_STSACK_STRING || type == DBR_CLASS_NAME) ? DBR_STRING : base;
        src.status = 3;           // HIGH
        src.severity = 1;         // MINOR
        src.secPastEpoch = 1000000000u;
        src.nsec = 123456789u;
        src.units = "mA";
        src.precision = 3;
        /* DBR_CHAR limits are unsigned bytes (EPICS), so use 0..255 there. */
        const double lo = (base == DBR_CHAR) ? 100 : 0;
        src.upperDisplay = lo + 100; src.lowerDisplay = lo - 100;
        src.upperAlarm = lo + 90; src.upperWarning = lo + 80;
        src.lowerWarning = lo - 80; src.lowerAlarm = lo - 90;
        src.upperControl = lo + 50; src.lowerControl = lo - 50;
        src.enumStrings.push_back("Off");
        src.enumStrings.push_back("On");
        src.enumStrings.push_back("Fault");
        src.ackt = 1; src.acks = 2;
        src.className = "calcout";
        const uint32_t count = 3;
        if(src.nativeType == DBR_STRING)
        {
            src.strings.push_back("alpha");
            src.strings.push_back("beta");
            src.strings.push_back("");
        }
        else
        {
            src.numbers.push_back(base == DBR_ENUM ? 2 : 7);
            src.numbers.push_back(base == DBR_CHAR || base == DBR_ENUM ? 1 : -5);
            src.numbers.push_back(base == DBR_FLOAT || base == DBR_DOUBLE ? 2.5 : 4);
        }
        std::vector<uint8_t> buf(dbrPayloadSize(type, count));
        CHECK(encodeDbr(type, src, count, buf.data()) == ECA_NORMAL);
        DbrSource got;
        CHECK(decodeDbr(type, count, buf.data(), buf.size(), got) == ECA_NORMAL);
        ++checked;

        if(type == DBR_CLASS_NAME)
        {
            CHECK(got.className == "calcout");
            continue;
        }
        CHECK(got.nativeType == base);
        if(src.nativeType == DBR_STRING)
            CHECK(got.strings == src.strings);
        else
            CHECK(got.numbers == src.numbers);
        if(type == DBR_STSACK_STRING)
        {
            CHECK(got.status == 3 && got.severity == 1 && got.ackt == 1 && got.acks == 2);
            continue;
        }
        if(fam >= 1)
            CHECK(got.status == 3 && got.severity == 1);
        if(fam == 2)
            CHECK(got.secPastEpoch == 1000000000u && got.nsec == 123456789u);
        if((fam == 3 || fam == 4) && base == DBR_ENUM)
            CHECK(got.enumStrings == src.enumStrings);
        if((fam == 3 || fam == 4) && base != DBR_ENUM && base != DBR_STRING)
        {
            CHECK(got.units == "mA");
            if(base == DBR_FLOAT || base == DBR_DOUBLE)
                CHECK(got.precision == 3);
            const double lo = (base == DBR_CHAR) ? 100 : 0;
            CHECK(got.upperDisplay == lo + 100 && got.lowerDisplay == lo - 100);
            CHECK(got.upperAlarm == lo + 90 && got.lowerAlarm == lo - 90);
            CHECK(got.upperWarning == lo + 80 && got.lowerWarning == lo - 80);
            if(fam == 4)
                CHECK(got.upperControl == lo + 50 && got.lowerControl == lo - 50);
        }
    }
    CHECK(checked == 37);   // 35 and 36 (PUT_ACKT/ACKS) are write-only
    /* A short payload yields only the elements it holds. */
    DbrSource src;
    src.numbers.assign(4, 1.5);
    std::vector<uint8_t> buf(dbrPayloadSize(DBR_TIME_DOUBLE, 4));
    encodeDbr(DBR_TIME_DOUBLE, src, 4, buf.data());
    DbrSource got;
    CHECK(decodeDbr(DBR_TIME_DOUBLE, 4, buf.data(), buf.size() - 8, got) == ECA_NORMAL &&
          got.numbers.size() == 3);
    CHECK(decodeDbr(DBR_TIME_DOUBLE, 1, buf.data(), 8, got) == ECA_BADCOUNT);
    CHECK(decodeDbr(99, 1, buf.data(), buf.size(), got) == ECA_BADTYPE);
}

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    testLayoutsAgainstStructs();
    testTimeDouble();
    testCtrlDouble();
    testGrShortAndChar();
    testEnum();
    testStringConversions();
    testSaturation();
    testCountAndPadding();
    testAckAndClass();
    testInvalidTypes();
    testDecodePut();
    testDecodeRoundTrip();
    if(failures)
    {
        std::printf("CADbrTest: FAIL (%d)\n", failures);
        return 1;
    }
    std::printf("CADbrTest: PASS (37 layouts vs db_access structs, metadata, conversions, saturation, puts, client decoding of all 37 readable types)\n");
    return 0;
}
