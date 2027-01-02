// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file CAWireTest.cpp
 * @brief Unit tests for CA/CAWire: header framing, extended headers, alignment,
 *        big-endian access and payload strings.
 */
#include "CA/CAWire.h"
#include "CA/CAProtocol.h"

#include <cstdio>
#include <cstring>

using namespace paras::ca;

static int failures = 0;
#define CHECK(cond) do { if(!(cond)) { ++failures; \
    std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while(0)

/** @brief Checks: spec example header. */
static void testSpecExampleHeader()
{
    /* CA_PROTO_READ_NOTIFY, DBR_GR_SHORT (22), 5 elements, SID 22, IOID 56:
     * the request from the protocol specification's example. */
    const uint8_t expected[16] = { 0x00, 0x0F, 0x00, 0x00, 0x00, 0x16, 0x00, 0x05,
                                   0x00, 0x00, 0x00, 0x16, 0x00, 0x00, 0x00, 0x38 };
    Header h;
    h.command = CMD_READ_NOTIFY;
    h.dataType = DBR_GR_SHORT;
    h.dataCount = 5;
    h.parameter1 = 22;
    h.parameter2 = 56;
    uint8_t out[24];
    CHECK(encodeHeader(h, kMinorVersion, out) == 16);
    CHECK(std::memcmp(out, expected, 16) == 0);

    Header d;
    CHECK(decodeHeader(expected, 16, d, kMinorVersion, 0x4000, true) == 16);
    CHECK(d.command == CMD_READ_NOTIFY && d.payloadSize == 0 && d.dataType == 22);
    CHECK(d.dataCount == 5 && d.parameter1 == 22 && d.parameter2 == 56 && !d.extended);
}

/** @brief Checks: need more. */
static void testNeedMore()
{
    uint8_t buf[24] = {};
    Header d;
    CHECK(decodeHeader(buf, 0, d, 13, 0x4000, true) == DECODE_NEED_MORE);
    CHECK(decodeHeader(buf, 15, d, 13, 0x4000, true) == DECODE_NEED_MORE);
    CHECK(decodeHeader(buf, 16, d, 13, 0x4000, true) == 16);
}

/** @brief Checks: extended boundaries. */
static void testExtendedBoundaries()
{
    uint8_t out[24];
    Header h;
    h.command = CMD_EVENT_ADD;

    h.payloadSize = kMaxSmallPayload;       // 0x3FF0: still standard
    h.dataCount = kMaxSmallCount;           // 0xFFFF: still standard
    CHECK(!needsExtendedHeader(h));
    CHECK(encodeHeader(h, 8, out) == 16);

    h.payloadSize = kMaxSmallPayload + 1;   // 0x3FF1: extended
    h.dataCount = 1;
    CHECK(needsExtendedHeader(h));
    CHECK(encodeHeader(h, 8, out) == 0);    // refused below CA 4.9
    CHECK(encodeHeader(h, 9, out) == 24);
    CHECK(load16(out + 2) == 0xFFFF && load16(out + 6) == 0);
    CHECK(load32(out + 16) == kMaxSmallPayload + 1 && load32(out + 20) == 1);

    h.payloadSize = 8;
    h.dataCount = 0x10000;                  // count alone forces extended
    CHECK(needsExtendedHeader(h));
    CHECK(encodeHeader(h, 13, out) == 24);

    /* Round trip of an extended header. */
    h.payloadSize = 1000000;
    h.dataCount = 125000;
    h.parameter1 = 7;
    h.parameter2 = 9;
    CHECK(encodeHeader(h, 13, out) == 24);
    Header d;
    CHECK(decodeHeader(out, 24, d, 13, 2000000, true) == 24);
    CHECK(d.extended && d.payloadSize == 1000000 && d.dataCount == 125000);
    CHECK(d.parameter1 == 7 && d.parameter2 == 9);

    /* Partial extended header, denied for an old peer, accepted when the
     * peer version is not known yet. */
    CHECK(decodeHeader(out, 20, d, 13, 2000000, true) == DECODE_NEED_MORE);
    CHECK(decodeHeader(out, 24, d, 8, 2000000, true) == DECODE_EXT_DENIED);
    CHECK(decodeHeader(out, 24, d, 0, 2000000, true) == 24);

    /* Too large for this server's limit. */
    CHECK(decodeHeader(out, 24, d, 13, 999999, true) == DECODE_BAD_SIZE);
}

/** @brief Checks: standard size limit and alignment. */
static void testStandardSizeLimitAndAlignment()
{
    uint8_t buf[16] = {};
    store16(buf, CMD_WRITE);
    store16(buf + 2, 0x4000);
    Header d;
    CHECK(decodeHeader(buf, 16, d, 13, 0x3FF0, true) == DECODE_BAD_SIZE);
    CHECK(decodeHeader(buf, 16, d, 13, 0x4000, true) == 16);

    store16(buf + 2, 12);   // not a multiple of 8
    CHECK(decodeHeader(buf, 16, d, 13, 0x4000, true) == DECODE_BAD_ALIGN);
    CHECK(decodeHeader(buf, 16, d, 13, 0x4000, false) == 16);

    /* 0xFFFF payload with a non-zero count is a (too large) standard header. */
    store16(buf + 2, 0xFFFF);
    store16(buf + 6, 1);
    CHECK(decodeHeader(buf, 16, d, 13, 0x4000, false) == DECODE_BAD_SIZE);
    CHECK(decodeHeader(buf, 16, d, 13, 0x10000, false) == 16);
    CHECK(!d.extended && d.payloadSize == 0xFFFF);
}

/** @brief Checks: float encoding. */
static void testFloatEncoding()
{
    uint8_t b[8];
    storeFloat(b, 1.0f);
    CHECK(b[0] == 0x3F && b[1] == 0x80 && b[2] == 0 && b[3] == 0);
    CHECK(loadFloat(b) == 1.0f);
    storeDouble(b, 1.0);
    CHECK(b[0] == 0x3F && b[1] == 0xF0 && b[2] == 0 && b[7] == 0);
    CHECK(loadDouble(b) == 1.0);
    storeDouble(b, -2.5);
    CHECK(loadDouble(b) == -2.5);
    store32(b, 0x01020304);
    CHECK(b[0] == 1 && b[3] == 4 && load32(b) == 0x01020304);
    store16(b, 0xABCD);
    CHECK(b[0] == 0xAB && b[1] == 0xCD && load16(b) == 0xABCD);
}

/** @brief Checks: padding. */
static void testPadding()
{
    CHECK(pad8(0) == 0);
    CHECK(pad8(1) == 8);
    CHECK(pad8(8) == 8);
    CHECK(pad8(9) == 16);
}

/** @brief Checks: payload string. */
static void testPayloadString()
{
    const uint8_t name[16] = { 'a', 'b', ':', 'c', 0, 0, 0, 0 };
    char out[40];
    CHECK(readPayloadString(name, 8, out, sizeof out) && std::strcmp(out, "ab:c") == 0);
    CHECK(!readPayloadString(name, 4, out, sizeof out));   // NUL outside payload
    CHECK(!readPayloadString(name, 8, out, 4));            // does not fit
    CHECK(readPayloadString(name, 8, out, 5));             // exactly fits
    CHECK(!readPayloadString(name, 8, out, 0));
}

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    testSpecExampleHeader();
    testNeedMore();
    testExtendedBoundaries();
    testStandardSizeLimitAndAlignment();
    testFloatEncoding();
    testPadding();
    testPayloadString();
    if(failures)
    {
        std::printf("CAWireTest: FAIL (%d)\n", failures);
        return 1;
    }
    std::printf("CAWireTest: PASS (headers, extended form, limits, alignment, endianness, strings)\n");
    return 0;
}
