// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ModbusProtocolTest.cpp
 * @brief ModbusProtocolTest: Modbus TCP frames, data types and word orders, the
 *        record link parser and the server's answers
 *        (DeviceSupport/ModbusProtocol).
 *
 * Frames are checked byte for byte against the examples of the Modbus
 * Application Protocol specification V1.1b3 (section 6) wrapped in MBAP.
 */
#include "ModbusProtocol.h"

#include <cmath>
#include <cstdio>
#include <string>

using namespace paras::modbus;

static int g_checks = 0, g_failures = 0;

#define CHECK(cond) do { ++g_checks; if(!(cond)) { ++g_failures; \
    std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while(0)

/** @brief True when the two are equal (NaN equals NaN). */
static bool same(const Frame& f, const std::vector<int>& bytes)
{
    if(f.size() != bytes.size())
        return false;
    for(std::size_t i = 0; i < f.size(); ++i)
        if(f[i] != bytes[i])
            return false;
    return true;
}

/** @brief Checks: request and reply frames. */
static void frames()
{
    /* Spec 6.3: read holding registers 108-110 (address 0x006B, 3 registers). */
    CHECK(same(readRequest(0x0102, 0x11, ReadHoldingRegisters, 0x006B, 3),
               { 0x01, 0x02, 0, 0, 0, 6, 0x11, 0x03, 0x00, 0x6B, 0x00, 0x03 }));
    /* Spec 6.5: write single coil 173 ON. */
    CHECK(same(writeSingleCoilRequest(1, 1, 0x00AC, true),
               { 0, 1, 0, 0, 0, 6, 1, 0x05, 0x00, 0xAC, 0xFF, 0x00 }));
    /* Spec 6.6: write single register 2 = 0x0003. */
    CHECK(same(writeSingleRegisterRequest(1, 1, 0x0001, 0x0003),
               { 0, 1, 0, 0, 0, 6, 1, 0x06, 0x00, 0x01, 0x00, 0x03 }));
    /* Spec 6.12: write registers 2-3 = 0x000A, 0x0102. */
    CHECK(same(writeMultipleRegistersRequest(1, 1, 0x0001, { 0x000A, 0x0102 }),
               { 0, 1, 0, 0, 0, 11, 1, 0x10, 0x00, 0x01, 0x00, 0x02, 0x04, 0x00, 0x0A, 0x01, 0x02 }));
    /* Spec 6.11: write 10 coils from 20: CD 01. */
    CHECK(same(writeMultipleCoilsRequest(1, 1, 0x0013, { 1, 0, 1, 1, 0, 0, 1, 1, 1, 0 }),
               { 0, 1, 0, 0, 0, 9, 1, 0x0F, 0x00, 0x13, 0x00, 0x0A, 0x02, 0xCD, 0x01 }));

    /* Responses. */
    Response r = parseResponse({ 0x01, 0x02, 0, 0, 0, 9, 0x11, 0x03, 0x06, 0x02, 0x2B, 0x00, 0x00, 0x00, 0x64 },
                               0x0102, 0x11, ReadHoldingRegisters, 3);
    CHECK(r.ok && r.registers.size() == 3 && r.registers[0] == 0x022B && r.registers[2] == 0x0064);
    /* Spec 6.1: read coils 20-38, CD 6B 05. */
    r = parseResponse({ 0, 7, 0, 0, 0, 6, 1, 0x01, 0x03, 0xCD, 0x6B, 0x05 }, 7, 1, ReadCoils, 19);
    CHECK(r.ok && r.bits.size() == 19 && r.bits[0] && !r.bits[1] && r.bits[2] && r.bits[16] && !r.bits[17] && r.bits[18]);
    /* Exception 2. */
    r = parseResponse({ 0, 7, 0, 0, 0, 3, 1, 0x83, 0x02 }, 7, 1, ReadHoldingRegisters, 1);
    CHECK(!r.ok && r.exception == 2 && r.error.find("illegal data address") != std::string::npos);
    /* Wrong transaction, unit, function, byte count. */
    CHECK(!parseResponse({ 0, 8, 0, 0, 0, 5, 1, 3, 2, 0, 1 }, 7, 1, ReadHoldingRegisters, 1).ok);
    CHECK(!parseResponse({ 0, 7, 0, 0, 0, 5, 2, 3, 2, 0, 1 }, 7, 1, ReadHoldingRegisters, 1).ok);
    CHECK(!parseResponse({ 0, 7, 0, 0, 0, 5, 1, 4, 2, 0, 1 }, 7, 1, ReadHoldingRegisters, 1).ok);
    CHECK(!parseResponse({ 0, 7, 0, 0, 0, 5, 1, 3, 4, 0, 1 }, 7, 1, ReadHoldingRegisters, 1).ok);
    CHECK(!parseResponse({ 0, 7, 0, 1, 0, 5, 1, 3, 2, 0, 1 }, 7, 1, ReadHoldingRegisters, 1).ok);   // protocol id
    CHECK(!parseResponse({ 0, 7, 0, 0, 0, 9, 1, 3, 2, 0, 1 }, 7, 1, ReadHoldingRegisters, 1).ok);   // length
    /* Write echo. */
    CHECK(parseResponse({ 0, 1, 0, 0, 0, 6, 1, 6, 0, 1, 0, 3 }, 1, 1, WriteSingleRegister, 1).ok);
}

/** @brief Checks: data types and word orders. */
static void types()
{
    uint16_t regs[4];
    /* FLOAT32 123.456 = 0x42F6E979. */
    CHECK(encodeNumber(123.456, TypeFloat32, OrderABCD, regs) && regs[0] == 0x42F6 && regs[1] == 0xE979);
    CHECK(encodeNumber(123.456, TypeFloat32, OrderCDAB, regs) && regs[0] == 0xE979 && regs[1] == 0x42F6);
    CHECK(encodeNumber(123.456, TypeFloat32, OrderBADC, regs) && regs[0] == 0xF642 && regs[1] == 0x79E9);
    CHECK(encodeNumber(123.456, TypeFloat32, OrderDCBA, regs) && regs[0] == 0x79E9 && regs[1] == 0xF642);
    const WordOrder orders[] = { OrderABCD, OrderCDAB, OrderBADC, OrderDCBA };
    for(int o = 0; o < 4; ++o)
    {
        CHECK(encodeNumber(-2.5e7, TypeFloat64, orders[o], regs) && decodeNumber(regs, TypeFloat64, orders[o]) == -2.5e7);
        CHECK(encodeNumber(-123456789, TypeInt32, orders[o], regs) && decodeInteger(regs, TypeInt32, orders[o]) == -123456789);
        CHECK(encodeNumber(4000000000.0, TypeUInt32, orders[o], regs) && decodeInteger(regs, TypeUInt32, orders[o]) == 4000000000LL);
        CHECK(std::fabs(decodeNumber((encodeNumber(3.25, TypeFloat32, orders[o], regs), regs), TypeFloat32, orders[o]) - 3.25) < 1e-9);
    }
    /* INT32 0x12345678 ABCD -> 1234 5678, CDAB -> 5678 1234. */
    CHECK(encodeNumber(0x12345678, TypeInt32, OrderABCD, regs) && regs[0] == 0x1234 && regs[1] == 0x5678);
    CHECK(encodeNumber(0x12345678, TypeInt32, OrderCDAB, regs) && regs[0] == 0x5678 && regs[1] == 0x1234);
    CHECK(encodeNumber(-1, TypeInt16, OrderABCD, regs) && regs[0] == 0xFFFF && decodeInteger(regs, TypeInt16, OrderABCD) == -1);
    CHECK(decodeInteger(regs, TypeUInt16, OrderABCD) == 65535);
    CHECK(encodeNumber(1234, TypeBcd16, OrderABCD, regs) && regs[0] == 0x1234 && decodeInteger(regs, TypeBcd16, OrderABCD) == 1234);
    /* Range checks. */
    CHECK(!encodeNumber(70000, TypeUInt16, OrderABCD, regs));
    CHECK(!encodeNumber(-1, TypeUInt16, OrderABCD, regs));
    CHECK(!encodeNumber(40000, TypeInt16, OrderABCD, regs));
    CHECK(!encodeNumber(10000, TypeBcd16, OrderABCD, regs));
    CHECK(!encodeNumber(NAN, TypeInt32, OrderABCD, regs));
    CHECK(encodeNumber(NAN, TypeFloat32, OrderABCD, regs) && std::isnan(decodeNumber(regs, TypeFloat32, OrderABCD)));
}

/** @brief Checks: link parsing. */
static void links()
{
    Link l;
    std::string e;
    CHECK(parseLink("@192.168.1.20:1502 unit=17 table=IR addr=100 type=FLOAT32 order=CDAB poll=250 timeout=500",
                    false, l, e));
    CHECK(l.host == "192.168.1.20" && l.port == 1502 && l.unit == 17 && l.table == InputRegisters &&
          l.address == 100 && l.type == TypeFloat32 && l.order == OrderCDAB && l.pollMs == 250 && l.timeoutMs == 500);
    CHECK(parseLink("@plc1 table=COIL addr=0x10", true, l, e) && l.port == 502 && l.type == TypeBit && l.address == 16);
    CHECK(parseLink("@plc1 table=HR addr=5 bit=3", true, l, e) && l.bit == 3 && l.type == TypeUInt16);
    CHECK(parseLink("@plc1 table=HR addr=5 type=BIT bit=15", false, l, e) && l.bit == 15);
    CHECK(!parseLink("@plc1 table=IR addr=0", true, l, e) && e.find("read-only") != std::string::npos);
    CHECK(!parseLink("@plc1 table=DI addr=0", true, l, e));
    CHECK(!parseLink("@plc1 table=HR", false, l, e));
    CHECK(!parseLink("@plc1 addr=4", false, l, e));
    CHECK(!parseLink("@plc1 table=XX addr=4", false, l, e));
    CHECK(!parseLink("@plc1 table=HR addr=70000", false, l, e));
    CHECK(!parseLink("@plc1 table=HR addr=65535 type=FLOAT32", false, l, e));
    CHECK(!parseLink("@plc1 table=HR addr=1 type=FLOAT32 bit=2", false, l, e));
    CHECK(!parseLink("@plc1 table=COIL addr=1 type=INT16", false, l, e));
    CHECK(!parseLink("@plc1 table=HR addr=1 type=BIT", false, l, e));
    CHECK(!parseLink("@plc1 table=HR addr=1 unit=300", false, l, e));
    CHECK(!parseLink("@plc1:0 table=HR addr=1", false, l, e));
    CHECK(!parseLink("@plc1 table=HR addr=1 color=red", false, l, e) && e.find("unknown key") != std::string::npos);
    CHECK(!parseLink("table=HR addr=1", false, l, e));
}

/** @brief Checks: the test server's answers. */
static void server()
{
    DataModel m(100);
    m.holdingRegisters[10] = 0x1234;
    m.coils[3] = true;
    Frame resp = serve(readRequest(5, 1, ReadHoldingRegisters, 10, 2), m);
    Response r = parseResponse(resp, 5, 1, ReadHoldingRegisters, 2);
    CHECK(r.ok && r.registers[0] == 0x1234 && r.registers[1] == 0);
    r = parseResponse(serve(readRequest(6, 1, ReadCoils, 0, 5), m), 6, 1, ReadCoils, 5);
    CHECK(r.ok && r.bits[3] && !r.bits[2]);
    r = parseResponse(serve(readRequest(7, 1, ReadHoldingRegisters, 99, 2), m), 7, 1, ReadHoldingRegisters, 2);
    CHECK(!r.ok && r.exception == IllegalDataAddress);
    r = parseResponse(serve(readRequest(8, 1, ReadHoldingRegisters, 0, 126), m), 8, 1, ReadHoldingRegisters, 126);
    CHECK(!r.ok && r.exception == IllegalDataValue);
    r = parseResponse(serve(writeMultipleRegistersRequest(9, 1, 20, { 1, 2, 3 }), m), 9, 1, WriteMultipleRegisters, 3);
    CHECK(r.ok && m.holdingRegisters[22] == 3);
    r = parseResponse(serve(writeSingleCoilRequest(10, 1, 4, true), m), 10, 1, WriteSingleCoil, 1);
    CHECK(r.ok && m.coils[4]);
    r = parseResponse(serve(writeMultipleCoilsRequest(11, 1, 50, { 1, 1, 0, 1 }), m), 11, 1, WriteMultipleCoils, 4);
    CHECK(r.ok && m.coils[50] && m.coils[51] && !m.coils[52] && m.coils[53]);
    Frame bad = readRequest(12, 1, ReadHoldingRegisters, 0, 1);
    bad[7] = 0x2B;   // function 43 (not supported)
    r = parseResponse(serve(bad, m), 12, 1, static_cast<Function>(0x2B), 1);
    CHECK(!r.ok && r.exception == IllegalFunction);
    Frame broken = readRequest(13, 1, ReadHoldingRegisters, 0, 1);
    broken[5] = 40;  // length disagrees with the frame
    CHECK(serve(broken, m).empty());
}

/**
 * @brief MC/DC: each check below flips one condition of a decision that the
 *        functional checks above reach only one way.
 */
static void mcdc()
{
    uint16_t regs[4];
    /* encodeNumber: n == 0 (BIT) / non-finite integer / range limits on each side. */
    CHECK(!encodeNumber(1, TypeBit, OrderABCD, regs));
    CHECK(!encodeNumber(INFINITY, TypeInt16, OrderABCD, regs));
    CHECK(!encodeNumber(-40000, TypeInt16, OrderABCD, regs));
    CHECK(!encodeNumber(-1, TypeUInt32, OrderABCD, regs));
    CHECK(!encodeNumber(5e9, TypeUInt32, OrderABCD, regs));
    CHECK(!encodeNumber(-3e9, TypeInt32, OrderABCD, regs));
    CHECK(!encodeNumber(3e9, TypeInt32, OrderABCD, regs));
    CHECK(!encodeNumber(-1, TypeBcd16, OrderABCD, regs));
    CHECK(encodeNumber(70000, TypeInt32, OrderABCD, regs));
    /* parseMbap: protocol id, length too small, length too large. */
    Mbap h;
    const uint8_t okHdr[7] = { 0, 1, 0, 0, 0, 6, 1 };
    const uint8_t badProto[7] = { 0, 1, 0, 9, 0, 6, 1 };
    const uint8_t shortLen[7] = { 0, 1, 0, 0, 0, 1, 1 };
    const uint8_t longLen[7] = { 0, 1, 0, 0, 1, 0, 1 };
    CHECK(parseMbap(okHdr, h));
    CHECK(!parseMbap(badProto, h));
    CHECK(!parseMbap(shortLen, h));
    CHECK(!parseMbap(longLen, h));
    /* parseResponse: too short; bit read byte count / declared count wrong. */
    CHECK(!parseResponse({ 0, 7, 0, 0, 0, 2, 1 }, 7, 1, ReadCoils, 8).ok);
    CHECK(!parseResponse({ 0, 7, 0, 0, 0, 4, 1, 1, 1, 0x05 }, 7, 1, ReadCoils, 9).ok);       // size ok for 8, not 9
    CHECK(!parseResponse({ 0, 7, 0, 0, 0, 4, 1, 1, 2, 0x05 }, 7, 1, ReadCoils, 8).ok);       // byte count field wrong
    CHECK(parseResponse({ 0, 7, 0, 0, 0, 4, 1, 1, 1, 0x05 }, 7, 1, ReadCoils, 8).ok);
    CHECK(!parseResponse({ 0, 7, 0, 0, 0, 5, 1, 3, 3, 0, 1 }, 7, 1, ReadHoldingRegisters, 1).ok); // register byte count field
    CHECK(!parseResponse({ 0, 7, 0, 0, 0, 4, 1, 0x83, 2, 0 }, 7, 1, ReadHoldingRegisters, 1).ok); // exception with extra byte
    CHECK(!parseResponse({ 0, 1, 0, 0, 0, 5, 1, 6, 0, 1, 0 }, 1, 1, WriteSingleRegister, 1).ok);  // short write echo

    DataModel m(100);
    /* serve: short / bad MBAP / length mismatch. */
    CHECK(serve({ 0, 1, 0, 0 }, m).empty());
    CHECK(serve({ 0, 1, 0, 7, 0, 6, 1, 3, 0, 0, 0, 1 }, m).empty());
    /* reads: wrong PDU size, count 0, count over the limit for bits. */
    Frame r = readRequest(1, 1, ReadCoils, 0, 1);
    r.push_back(0); r[5]++;
    CHECK(parseResponse(serve(r, m), 1, 1, ReadCoils, 1).exception == IllegalDataValue);
    CHECK(parseResponse(serve(readRequest(1, 1, ReadCoils, 0, 0), m), 1, 1, ReadCoils, 0).exception == IllegalDataValue);
    CHECK(parseResponse(serve(readRequest(1, 1, ReadCoils, 0, 2001), m), 1, 1, ReadCoils, 2001).exception == IllegalDataValue);
    CHECK(parseResponse(serve(readRequest(1, 1, ReadDiscreteInputs, 0, 9), m), 1, 1, ReadDiscreteInputs, 9).ok);
    CHECK(parseResponse(serve(readRequest(1, 1, ReadInputRegisters, 0, 2), m), 1, 1, ReadInputRegisters, 2).ok);
    /* single writes: wrong size, bad coil value, address out of range. */
    Frame w = writeSingleCoilRequest(1, 1, 0, true);
    w.push_back(0); w[5]++;
    CHECK(parseResponse(serve(w, m), 1, 1, WriteSingleCoil, 1).exception == IllegalDataValue);
    w = writeSingleCoilRequest(1, 1, 0, true); w[10] = 0x12;
    CHECK(parseResponse(serve(w, m), 1, 1, WriteSingleCoil, 1).exception == IllegalDataValue);
    w = writeSingleCoilRequest(1, 1, 0, true); w[10] = 0x00; w[11] = 0x01;
    CHECK(parseResponse(serve(w, m), 1, 1, WriteSingleCoil, 1).exception == IllegalDataValue);
    CHECK(parseResponse(serve(writeSingleCoilRequest(1, 1, 0, false), m), 1, 1, WriteSingleCoil, 1).ok);
    CHECK(parseResponse(serve(writeSingleCoilRequest(1, 1, 500, true), m), 1, 1, WriteSingleCoil, 1).exception == IllegalDataAddress);
    CHECK(parseResponse(serve(writeSingleRegisterRequest(1, 1, 500, 1), m), 1, 1, WriteSingleRegister, 1).exception == IllegalDataAddress);
    /* multiple writes: short PDU, count 0, over the limit, byte count, PDU size, address. */
    w = writeMultipleRegistersRequest(1, 1, 0, { 1 }); w.resize(11); w[5] = 5;
    CHECK(parseResponse(serve(w, m), 1, 1, WriteMultipleRegisters, 1).exception == IllegalDataValue);
    w = writeMultipleRegistersRequest(1, 1, 0, { 1 }); w[10] = 0; w[11] = 0;
    CHECK(parseResponse(serve(w, m), 1, 1, WriteMultipleRegisters, 1).exception == IllegalDataValue);
    /* 124 registers exceed the 260-byte ADU: dropped at the MBAP check, so
     * the quantity limit of FC 16 is a second line of defence (justified in
     * docs/COVERAGE_JUSTIFICATION.md). */
    w = writeMultipleRegistersRequest(1, 1, 0, std::vector<uint16_t>(124, 1));
    CHECK(serve(w, m).empty());
    w = writeMultipleRegistersRequest(1, 1, 0, { 1, 2 }); w[12] = 3;
    CHECK(parseResponse(serve(w, m), 1, 1, WriteMultipleRegisters, 2).exception == IllegalDataValue);
    w = writeMultipleRegistersRequest(1, 1, 0, { 1, 2 }); w.push_back(0); w[5]++;
    CHECK(parseResponse(serve(w, m), 1, 1, WriteMultipleRegisters, 2).exception == IllegalDataValue);
    CHECK(parseResponse(serve(writeMultipleRegistersRequest(1, 1, 99, { 1, 2 }), m), 1, 1, WriteMultipleRegisters, 2).exception == IllegalDataAddress);
    CHECK(parseResponse(serve(writeMultipleCoilsRequest(1, 1, 99, { 1, 1 }), m), 1, 1, WriteMultipleCoils, 2).exception == IllegalDataAddress);

    /* parseLink: every alias, leading blanks, no '@', bad port, numbers. */
    Link l;
    std::string e;
    CHECK(parseLink("  \t@h table=HR addr=1", false, l, e) && l.host == "h");
    CHECK(parseLink("h:1502 table=holding address=1", false, l, e) && l.port == 1502);
    CHECK(parseLink("@h table=input addr=1", false, l, e) && l.table == InputRegisters);
    CHECK(parseLink("@h table=coils addr=1", false, l, e) && l.table == Coils);
    CHECK(parseLink("@h table=discrete addr=1", false, l, e) && l.table == DiscreteInputs);
    CHECK(parseLink("@h table=hr addr=1 type=float", false, l, e) && l.type == TypeFloat32);
    CHECK(parseLink("@h table=HR addr=1 type=double", false, l, e) && l.type == TypeFloat64);
    CHECK(parseLink("@h table=HR addr=1 type=bcd", false, l, e) && l.type == TypeBcd16);
    CHECK(parseLink("@h table=HR addr=1 type=INT32 order=abcd", false, l, e) && l.order == OrderABCD);
    CHECK(parseLink("@h table=HR addr=1 type=INT32 order=big", false, l, e) && l.order == OrderABCD);
    CHECK(parseLink("@h table=HR addr=1 type=INT32 order=wordswap", false, l, e) && l.order == OrderCDAB);
    CHECK(parseLink("@h table=HR addr=1 type=INT32 order=BADC", false, l, e) && l.order == OrderBADC);
    CHECK(parseLink("@h table=HR addr=1 type=INT32 order=byteswap", false, l, e) && l.order == OrderBADC);
    CHECK(parseLink("@h table=HR addr=1 type=INT32 order=DCBA", false, l, e) && l.order == OrderDCBA);
    CHECK(parseLink("@h table=HR addr=1 type=INT32 order=little", false, l, e) && l.order == OrderDCBA);
    CHECK(!parseLink("@h table=HR addr=1 order=sideways", false, l, e));
    CHECK(!parseLink("@h table=HR addr=1 poll=abc", false, l, e));
    CHECK(!parseLink("@h table=HR addr=1 poll=5", false, l, e));
    CHECK(parseLink("@h table=HR addr=1 poll=10", false, l, e) && l.pollMs == 10);
    CHECK(!parseLink("@h table=HR addr=1 timeout=x", false, l, e));
    CHECK(!parseLink("@h table=HR addr=1 timeout=9", false, l, e));
    CHECK(!parseLink("@h table=HR addr=1 timeout=60001", false, l, e));
    CHECK(!parseLink("@h:abc table=HR addr=1", false, l, e));
    CHECK(!parseLink("@h table=HR addr=-1", false, l, e));
    CHECK(!parseLink("@h table=HR addr=1x", false, l, e));
    CHECK(!parseLink("", false, l, e));
    CHECK(!parseLink("@:502 table=HR addr=1", false, l, e));
    CHECK(parseLink("@h table=COIL addr=1 type=BIT", false, l, e));
    CHECK(!parseLink("@h table=COIL addr=1 bit=2", false, l, e));
    CHECK(parseLink("@h table=DI addr=2", false, l, e) && l.type == TypeBit);
    CHECK(!parseLink("@h table=HR addr=1 type=INT32 bit=2", false, l, e));
    CHECK(parseLink("@h table=HR addr=65534 type=INT32", false, l, e));
    CHECK(describeLink(l).find("INT32 ABCD") != std::string::npos);
    CHECK(parseLink("@h table=HR addr=1 type=FLOAT32 order=BADC", false, l, e) && describeLink(l).find("BADC") != std::string::npos);
    CHECK(parseLink("@h table=HR addr=1 type=FLOAT32 order=DCBA", false, l, e) && describeLink(l).find("DCBA") != std::string::npos);
    CHECK(parseLink("@h table=HR addr=1 bit=4", false, l, e) && describeLink(l).find("bit 4") != std::string::npos);
    CHECK(parseLink("@h table=COIL addr=1", true, l, e) && describeLink(l).find("COIL") != std::string::npos);
    CHECK(std::string(exceptionName(ServerDeviceBusy)) == "server device busy" &&
          std::string(exceptionName(99)) == "exception" && std::string(typeName(TypeBcd16)) == "BCD16");
}

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    mcdc();
    frames();
    types();
    links();
    server();
    if(g_failures != 0)
    {
        std::printf("ModbusProtocolTest: FAIL (%d of %d checks)\n", g_failures, g_checks);
        return 1;
    }
    std::printf("ModbusProtocolTest: PASS (%d checks: frames as in the specification, data types and word orders, "
                "links, server answers)\n", g_checks);
    return 0;
}
