// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ModbusProtocol.cpp
 * @brief Modbus frames and data types (ModbusProtocol.h): request builders,
 *        response parsing (with exception codes), the server side used by the
 *        test server (serve), 16/32/64-bit and float encodings in each word
 *        order, and the record link syntax (\@host[:port] ...).
 */
#include "ModbusProtocol.h"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <sstream>

namespace paras {
namespace modbus {

/** @brief The Modbus exception codes in words (ILLEGAL FUNCTION ...). */
const char* exceptionName(int code)
{
    switch(code)
    {
    case IllegalFunction: return "illegal function";
    case IllegalDataAddress: return "illegal data address";
    case IllegalDataValue: return "illegal data value";
    case ServerDeviceFailure: return "server device failure";
    case Acknowledge: return "acknowledge";
    case ServerDeviceBusy: return "server device busy";
    case GatewayPathUnavailable: return "gateway path unavailable";
    case GatewayTargetFailedToRespond: return "gateway target failed to respond";
    default: return "exception";
    }
}

/** @brief "COIL", "DI", "HR" or "IR". */
const char* tableName(Table table)
{
    switch(table)
    {
    case Coils: return "COIL";
    case DiscreteInputs: return "DI";
    case HoldingRegisters: return "HR";
    default: return "IR";
    }
}

/** @brief True for the one-bit tables (coils, discrete inputs). */
bool isBitTable(Table table) { return table == Coils || table == DiscreteInputs; }

int registersFor(DataType type)
{
    switch(type)
    {
    case TypeBit: return 0;
    case TypeUInt32: case TypeInt32: case TypeFloat32: return 2;
    case TypeFloat64: return 4;
    default: return 1;
    }
}

/**
 * @brief The data type's name (BIT, UINT16, INT16, ...
 *
 * FLOAT64).
 */
const char* typeName(DataType type)
{
    switch(type)
    {
    case TypeBit: return "BIT";
    case TypeUInt16: return "UINT16";
    case TypeInt16: return "INT16";
    case TypeUInt32: return "UINT32";
    case TypeInt32: return "INT32";
    case TypeFloat32: return "FLOAT32";
    case TypeFloat64: return "FLOAT64";
    default: return "BCD16";
    }
}

/** @brief True for FLOAT32 and FLOAT64. */
bool isFloatType(DataType type) { return type == TypeFloat32 || type == TypeFloat64; }

/* ---- Value <-> registers ------------------------------------------------------- */

namespace {

/**
 * @brief Bytes of the value, most significant first (A B C D ...), from the
 *        wire registers in the given order. n = number of registers (1, 2 or
 *        4).
 */
void wireToBigEndian(const uint16_t* regs, int n, WordOrder order, uint8_t* out)
{
    for(int w = 0; w < n; ++w)
    {
        /* Which value word sits in wire register w. */
        const bool wordSwap = order == OrderCDAB || order == OrderDCBA;
        const bool byteSwap = order == OrderBADC || order == OrderDCBA;
        const int word = wordSwap ? (n - 1 - w) : w;
        const uint8_t hi = static_cast<uint8_t>(regs[w] >> 8), lo = static_cast<uint8_t>(regs[w]);
        out[2 * word] = byteSwap ? lo : hi;
        out[2 * word + 1] = byteSwap ? hi : lo;
    }
}

/**
 * @brief Put `n` registers from big-endian bytes in the device's word and byte
 *        order (ABCD, CDAB, BADC, DCBA).
 */
void bigEndianToWire(const uint8_t* in, int n, WordOrder order, uint16_t* regs)
{
    for(int w = 0; w < n; ++w)
    {
        const bool wordSwap = order == OrderCDAB || order == OrderDCBA;
        const bool byteSwap = order == OrderBADC || order == OrderDCBA;
        const int word = wordSwap ? (n - 1 - w) : w;
        const uint8_t a = in[2 * word], b = in[2 * word + 1];
        regs[w] = byteSwap ? static_cast<uint16_t>((b << 8) | a) : static_cast<uint16_t>((a << 8) | b);
    }
}

/** @brief The first `count` bytes as a big-endian unsigned number. */
uint64_t bigEndianValue(const uint8_t* bytes, int count)
{
    uint64_t v = 0;
    for(int i = 0; i < count; ++i)
        v = (v << 8) | bytes[i];
    return v;
}

} // namespace

/**
 * @brief Registers to an integer of the given type, in the given word order.
 */
int64_t decodeInteger(const uint16_t* regs, DataType type, WordOrder order)
{
    const int n = registersFor(type);
    uint8_t b[8] = { 0 };
    if(n == 0)
        return regs[0] ? 1 : 0;
    wireToBigEndian(regs, n, order, b);
    const uint64_t raw = bigEndianValue(b, 2 * n);
    switch(type)
    {
    case TypeInt16: return static_cast<int16_t>(raw);
    case TypeInt32: return static_cast<int32_t>(raw);
    case TypeBcd16:
    {
        int64_t v = 0;
        for(int shift = 12; shift >= 0; shift -= 4)
            v = v * 10 + static_cast<int64_t>((raw >> shift) & 0xf);
        return v;
    }
    case TypeFloat32: case TypeFloat64:
        return static_cast<int64_t>(decodeNumber(regs, type, order));
    default: return static_cast<int64_t>(raw);
    }
}

/** @brief Registers to a number (integers or IEEE floats). */
double decodeNumber(const uint16_t* regs, DataType type, WordOrder order)
{
    if(type == TypeFloat32 || type == TypeFloat64)
    {
        const int n = registersFor(type);
        uint8_t b[8] = { 0 };
        wireToBigEndian(regs, n, order, b);
        const uint64_t raw = bigEndianValue(b, 2 * n);
        if(type == TypeFloat32)
        {
            const uint32_t r32 = static_cast<uint32_t>(raw);
            float f;
            std::memcpy(&f, &r32, sizeof(f));
            return f;
        }
        double d;
        std::memcpy(&d, &raw, sizeof(d));
        return d;
    }
    return static_cast<double>(decodeInteger(regs, type, order));
}

/** @brief A number to registers; false if it does not fit the type. */
bool encodeNumber(double value, DataType type, WordOrder order, uint16_t* regs)
{
    const int n = registersFor(type);
    if(n == 0 || (!std::isfinite(value) && !isFloatType(type)))
        return false;
    uint64_t raw = 0;
    switch(type)
    {
    case TypeUInt16:
        if(value < 0 || value > 65535.0) return false;
        raw = static_cast<uint64_t>(std::llround(value)); break;
    case TypeInt16:
        if(value < -32768.0 || value > 32767.0) return false;
        raw = static_cast<uint16_t>(static_cast<int16_t>(std::llround(value))); break;
    case TypeUInt32:
        if(value < 0 || value > 4294967295.0) return false;
        raw = static_cast<uint64_t>(std::llround(value)); break;
    case TypeInt32:
        if(value < -2147483648.0 || value > 2147483647.0) return false;
        raw = static_cast<uint32_t>(static_cast<int32_t>(std::llround(value))); break;
    case TypeBcd16:
    {
        if(value < 0 || value > 9999.0) return false;
        long long v = std::llround(value);
        for(int shift = 0; shift <= 12; shift += 4, v /= 10)
            raw |= static_cast<uint64_t>(v % 10) << shift;
        break;
    }
    case TypeFloat32:
    {
        const float f = static_cast<float>(value);
        uint32_t r32;
        std::memcpy(&r32, &f, sizeof(r32));
        raw = r32; break;
    }
    case TypeFloat64:
        std::memcpy(&raw, &value, sizeof(raw)); break;
    default: return false;
    }
    uint8_t b[8];
    for(int i = 0; i < 2 * n; ++i)
        b[i] = static_cast<uint8_t>(raw >> (8 * (2 * n - 1 - i)));
    bigEndianToWire(b, n, order, regs);
    return true;
}

/* ---- Frames ------------------------------------------------------------------- */

namespace {

/** @brief Append a 16-bit value big-endian. */
void put16(Frame& f, uint16_t v)
{
    f.push_back(static_cast<uint8_t>(v >> 8));
    f.push_back(static_cast<uint8_t>(v));
}

/** @brief A big-endian 16-bit value. */
uint16_t get16(const uint8_t* p) { return static_cast<uint16_t>((p[0] << 8) | p[1]); }

/**
 * @brief The start of a Modbus/TCP frame: the MBAP header (transaction,
 *        protocol 0, length to fill, unit) and the function code.
 */
Frame header(uint16_t transaction, uint8_t unit, uint8_t function)
{
    Frame f;
    f.reserve(kMaxAduSize);
    put16(f, transaction);
    put16(f, 0);
    put16(f, 0);          // length, set by finish()
    f.push_back(unit);
    f.push_back(function);
    return f;
}

/** @brief Fill in the MBAP length field. */
Frame finish(Frame f)
{
    const uint16_t length = static_cast<uint16_t>(f.size() - 6);
    f[4] = static_cast<uint8_t>(length >> 8);
    f[5] = static_cast<uint8_t>(length);
    return f;
}

} // namespace

/**
 * @brief A read request (functions 1 to 4) for `count` items from `address`.
 */
Frame readRequest(uint16_t transaction, uint8_t unit, Function function, uint16_t address,
                  uint16_t count)
{
    Frame f = header(transaction, unit, static_cast<uint8_t>(function));
    put16(f, address);
    put16(f, count);
    return finish(f);
}

/** @brief A Write Single Coil request (function 5): 0xFF00 on, 0x0000 off. */
Frame writeSingleCoilRequest(uint16_t transaction, uint8_t unit, uint16_t address, bool on)
{
    Frame f = header(transaction, unit, WriteSingleCoil);
    put16(f, address);
    put16(f, on ? 0xFF00 : 0x0000);
    return finish(f);
}

/** @brief A Write Single Register request (function 6). */
Frame writeSingleRegisterRequest(uint16_t transaction, uint8_t unit, uint16_t address,
                                 uint16_t value)
{
    Frame f = header(transaction, unit, WriteSingleRegister);
    put16(f, address);
    put16(f, value);
    return finish(f);
}

/** @brief A Write Multiple Registers request (function 16). */
Frame writeMultipleRegistersRequest(uint16_t transaction, uint8_t unit, uint16_t address,
                                    const std::vector<uint16_t>& values)
{
    Frame f = header(transaction, unit, WriteMultipleRegisters);
    put16(f, address);
    put16(f, static_cast<uint16_t>(values.size()));
    f.push_back(static_cast<uint8_t>(2 * values.size()));
    for(std::size_t i = 0; i < values.size(); ++i)
        put16(f, values[i]);
    return finish(f);
}

/** @brief Function 15: coils packed 8 per byte, lowest address in bit 0. */
Frame writeMultipleCoilsRequest(uint16_t transaction, uint8_t unit, uint16_t address,
                                const std::vector<bool>& values)
{
    Frame f = header(transaction, unit, WriteMultipleCoils);
    put16(f, address);
    put16(f, static_cast<uint16_t>(values.size()));
    const std::size_t bytes = (values.size() + 7) / 8;
    f.push_back(static_cast<uint8_t>(bytes));
    for(std::size_t i = 0; i < bytes; ++i)
    {
        uint8_t b = 0;
        for(std::size_t bit = 0; bit < 8 && 8 * i + bit < values.size(); ++bit)
            if(values[8 * i + bit])
                b |= static_cast<uint8_t>(1u << bit);
        f.push_back(b);
    }
    return finish(f);
}

/**
 * @brief Decode an MBAP header.
 *
 * @return false when the protocol is not 0 or the length is impossible
 */
bool parseMbap(const uint8_t* data, Mbap& h)
{
    h.transaction = get16(data);
    h.protocol = get16(data + 2);
    h.length = get16(data + 4);
    h.unit = data[6];
    return h.protocol == 0 && h.length >= 2 && h.length <= kMaxAduSize - 6;
}

/**
 * @brief Check a response against its request (transaction, unit, function,
 *        length) and extract the data, or the exception code.
 */
Response parseResponse(const Frame& adu, uint16_t transaction, uint8_t unit,
                       Function function, uint16_t count)
{
    Response r;
    r.ok = false;
    r.exception = 0;
    Mbap h;
    if(adu.size() < kMbapSize + 1 || !parseMbap(adu.data(), h) ||
       adu.size() != 6u + h.length)
    {
        r.error = "malformed frame";
        return r;
    }
    if(h.transaction != transaction)
    {
        r.error = "transaction id mismatch";
        return r;
    }
    if(h.unit != unit)
    {
        r.error = "unit id mismatch";
        return r;
    }
    const uint8_t* pdu = adu.data() + kMbapSize;
    const std::size_t pduSize = adu.size() - kMbapSize;
    if(pdu[0] == (function | 0x80))
    {
        if(pduSize != 2)
        {
            r.error = "malformed exception response";
            return r;
        }
        r.exception = pdu[1];
        r.error = std::string("exception ") + std::to_string(pdu[1]) + " (" + exceptionName(pdu[1]) + ")";
        return r;
    }
    if(pdu[0] != function)
    {
        r.error = "function code mismatch";
        return r;
    }
    switch(function)
    {
    case ReadCoils:
    case ReadDiscreteInputs:
    {
        const std::size_t bytes = (count + 7u) / 8u;
        if(pduSize != 2 + bytes || pdu[1] != bytes)
        {
            r.error = "byte count mismatch";
            return r;
        }
        r.bits.resize(count);
        for(std::size_t i = 0; i < count; ++i)
            r.bits[i] = (pdu[2 + i / 8] >> (i % 8)) & 1;
        break;
    }
    case ReadHoldingRegisters:
    case ReadInputRegisters:
    {
        if(pduSize != 2u + 2u * count || pdu[1] != 2u * count)
        {
            r.error = "byte count mismatch";
            return r;
        }
        r.registers.resize(count);
        for(std::size_t i = 0; i < count; ++i)
            r.registers[i] = get16(pdu + 2 + 2 * i);
        break;
    }
    default:
        /* Writes echo address and value/quantity: 5 bytes of PDU. */
        if(pduSize != 5)
        {
            r.error = "malformed write response";
            return r;
        }
        break;
    }
    r.ok = true;
    return r;
}

/* ---- Server ------------------------------------------------------------------- */

namespace {

/**
 * @brief An exception reply for `function` with exception `code` (used by the
 *        test server).
 */
Frame exceptionFrame(const Mbap& h, uint8_t function, uint8_t code)
{
    Frame f = header(h.transaction, h.unit, static_cast<uint8_t>(function | 0x80));
    f.push_back(code);
    return finish(f);
}

} // namespace

/**
 * @brief The server side (the test server): answer a request from the data
 *        model, or with an exception frame.
 */
Frame serve(const Frame& request, DataModel& model)
{
    Mbap h;
    if(request.size() < kMbapSize + 1 || !parseMbap(request.data(), h) ||
       request.size() != 6u + h.length)
        return Frame();
    const uint8_t* pdu = request.data() + kMbapSize;
    const std::size_t pduSize = request.size() - kMbapSize;
    const uint8_t function = pdu[0];
    switch(function)
    {
    case ReadCoils:
    case ReadDiscreteInputs:
    case ReadHoldingRegisters:
    case ReadInputRegisters:
    {
        if(pduSize != 5)
            return exceptionFrame(h, function, IllegalDataValue);
        const uint16_t address = get16(pdu + 1), count = get16(pdu + 3);
        const bool bits = function <= ReadDiscreteInputs;
        if(count == 0 || count > (bits ? kMaxReadBits : kMaxReadRegisters))
            return exceptionFrame(h, function, IllegalDataValue);
        const std::size_t size = function == ReadCoils ? model.coils.size()
                               : function == ReadDiscreteInputs ? model.discreteInputs.size()
                               : function == ReadHoldingRegisters ? model.holdingRegisters.size()
                               : model.inputRegisters.size();
        if(static_cast<std::size_t>(address) + count > size)
            return exceptionFrame(h, function, IllegalDataAddress);
        Frame f = header(h.transaction, h.unit, function);
        if(bits)
        {
            const std::vector<bool>& table = function == ReadCoils ? model.coils : model.discreteInputs;
            const std::size_t bytes = (count + 7u) / 8u;
            f.push_back(static_cast<uint8_t>(bytes));
            for(std::size_t i = 0; i < bytes; ++i)
            {
                uint8_t b = 0;
                for(std::size_t bit = 0; bit < 8 && 8 * i + bit < count; ++bit)
                    if(table[address + 8 * i + bit])
                        b |= static_cast<uint8_t>(1u << bit);
                f.push_back(b);
            }
        }
        else
        {
            const std::vector<uint16_t>& table = function == ReadHoldingRegisters
                ? model.holdingRegisters : model.inputRegisters;
            f.push_back(static_cast<uint8_t>(2 * count));
            for(uint16_t i = 0; i < count; ++i)
                put16(f, table[address + i]);
        }
        return finish(f);
    }
    case WriteSingleCoil:
    case WriteSingleRegister:
    {
        if(pduSize != 5)
            return exceptionFrame(h, function, IllegalDataValue);
        const uint16_t address = get16(pdu + 1), value = get16(pdu + 3);
        if(function == WriteSingleCoil)
        {
            if(value != 0xFF00 && value != 0x0000)
                return exceptionFrame(h, function, IllegalDataValue);
            if(address >= model.coils.size())
                return exceptionFrame(h, function, IllegalDataAddress);
            model.coils[address] = value == 0xFF00;
        }
        else
        {
            if(address >= model.holdingRegisters.size())
                return exceptionFrame(h, function, IllegalDataAddress);
            model.holdingRegisters[address] = value;
        }
        Frame f = header(h.transaction, h.unit, function);
        put16(f, address);
        put16(f, value);
        return finish(f);
    }
    case WriteMultipleCoils:
    case WriteMultipleRegisters:
    {
        if(pduSize < 6)
            return exceptionFrame(h, function, IllegalDataValue);
        const uint16_t address = get16(pdu + 1), count = get16(pdu + 3);
        const uint8_t bytes = pdu[5];
        const bool coils = function == WriteMultipleCoils;
        const std::size_t expected = coils ? (count + 7u) / 8u : 2u * count;
        if(count == 0 || count > (coils ? kMaxWriteBits : kMaxWriteRegisters) ||
           bytes != expected || pduSize != 6u + bytes)
            return exceptionFrame(h, function, IllegalDataValue);
        const std::size_t size = coils ? model.coils.size() : model.holdingRegisters.size();
        if(static_cast<std::size_t>(address) + count > size)
            return exceptionFrame(h, function, IllegalDataAddress);
        for(uint16_t i = 0; i < count; ++i)
        {
            if(coils)
                model.coils[address + i] = (pdu[6 + i / 8] >> (i % 8)) & 1;
            else
                model.holdingRegisters[address + i] = get16(pdu + 6 + 2 * i);
        }
        Frame f = header(h.transaction, h.unit, function);
        put16(f, address);
        put16(f, count);
        return finish(f);
    }
    default:
        return exceptionFrame(h, function, IllegalFunction);
    }
}

/* ---- Link ------------------------------------------------------------------------ */

namespace {

/**
 * @brief A non-negative integer (decimal, 0x hex or 0 octal) at most `max`.
 *
 * @return false otherwise
 */
bool parseUnsigned(const std::string& text, long max, long& out)
{
    if(text.empty())
        return false;
    char* end = 0;
    const long v = std::strtol(text.c_str(), &end, 0);
    if(*end != '\0' || v < 0 || v > max)
        return false;
    out = v;
    return true;
}

/** @brief `s` in upper case (ASCII). */
std::string upper(std::string s)
{
    for(std::size_t i = 0; i < s.size(); ++i)
        if(s[i] >= 'a' && s[i] <= 'z')
            s[i] = static_cast<char>(s[i] - 'a' + 'A');
    return s;
}

} // namespace

/**
 * @brief The record link: "\@host[:port] [unit=N] table=HR|IR|COIL|DI addr=N
 *        [type=T] [order=ABCD] ..." (ModbusProtocol.h, docs/MODBUS.md).
 *
 * Errors say which word is wrong.
 */
bool parseLink(const std::string& raw, bool output, Link& link, std::string& error)
{
    link = Link();
    std::string text = raw;
    while(!text.empty() && (text[0] == ' ' || text[0] == '\t'))
        text.erase(0, 1);
    if(!text.empty() && text[0] == '@')
        text.erase(0, 1);
    std::istringstream in(text);
    std::string word;
    if(!(in >> word) || word.find('=') != std::string::npos)
    {
        error = "the link must start with @host[:port]";
        return false;
    }
    const std::string::size_type colon = word.rfind(':');
    link.host = colon == std::string::npos ? word : word.substr(0, colon);
    if(colon != std::string::npos)
    {
        long port = 0;
        if(!parseUnsigned(word.substr(colon + 1), 65535, port) || port == 0)
        {
            error = "bad port in '" + word + "'";
            return false;
        }
        link.port = static_cast<uint16_t>(port);
    }
    if(link.host.empty())
    {
        error = "no host";
        return false;
    }
    bool haveTable = false, haveAddress = false, haveType = false;
    while(in >> word)
    {
        const std::string::size_type eq = word.find('=');
        if(eq == std::string::npos)
        {
            error = "expected key=value, got '" + word + "'";
            return false;
        }
        const std::string key = upper(word.substr(0, eq)), value = word.substr(eq + 1);
        const std::string V = upper(value);
        long n = 0;
        if(key == "UNIT")
        {
            if(!parseUnsigned(value, 255, n)) { error = "unit must be 0..255"; return false; }
            link.unit = static_cast<uint8_t>(n);
        }
        else if(key == "TABLE")
        {
            haveTable = true;
            if(V == "HR" || V == "HOLDING") link.table = HoldingRegisters;
            else if(V == "IR" || V == "INPUT") link.table = InputRegisters;
            else if(V == "COIL" || V == "COILS") link.table = Coils;
            else if(V == "DI" || V == "DISCRETE") link.table = DiscreteInputs;
            else { error = "table must be HR, IR, COIL or DI"; return false; }
        }
        else if(key == "ADDR" || key == "ADDRESS")
        {
            haveAddress = true;
            if(!parseUnsigned(value, 65535, n)) { error = "addr must be 0..65535"; return false; }
            link.address = static_cast<uint16_t>(n);
        }
        else if(key == "TYPE")
        {
            haveType = true;
            if(V == "UINT16") link.type = TypeUInt16;
            else if(V == "INT16") link.type = TypeInt16;
            else if(V == "UINT32") link.type = TypeUInt32;
            else if(V == "INT32") link.type = TypeInt32;
            else if(V == "FLOAT32" || V == "FLOAT") link.type = TypeFloat32;
            else if(V == "FLOAT64" || V == "DOUBLE") link.type = TypeFloat64;
            else if(V == "BCD16" || V == "BCD") link.type = TypeBcd16;
            else if(V == "BIT") link.type = TypeBit;
            else { error = "unknown type '" + value + "'"; return false; }
        }
        else if(key == "ORDER")
        {
            if(V == "ABCD" || V == "BIG") link.order = OrderABCD;
            else if(V == "CDAB" || V == "WORDSWAP") link.order = OrderCDAB;
            else if(V == "BADC" || V == "BYTESWAP") link.order = OrderBADC;
            else if(V == "DCBA" || V == "LITTLE") link.order = OrderDCBA;
            else { error = "order must be ABCD, CDAB, BADC or DCBA"; return false; }
        }
        else if(key == "BIT")
        {
            if(!parseUnsigned(value, 15, n)) { error = "bit must be 0..15"; return false; }
            link.bit = static_cast<int>(n);
        }
        else if(key == "POLL")
        {
            if(!parseUnsigned(value, 3600000, n) || n < 10) { error = "poll must be 10..3600000 ms"; return false; }
            link.pollMs = static_cast<int>(n);
        }
        else if(key == "TIMEOUT")
        {
            if(!parseUnsigned(value, 60000, n) || n < 10) { error = "timeout must be 10..60000 ms"; return false; }
            link.timeoutMs = static_cast<int>(n);
        }
        else
        {
            error = "unknown key '" + word.substr(0, eq) + "'";
            return false;
        }
    }
    if(!haveTable || !haveAddress)
    {
        error = "table= and addr= are required";
        return false;
    }
    if(isBitTable(link.table))
    {
        if(haveType && link.type != TypeBit)
        {
            error = std::string("table ") + tableName(link.table) + " holds bits: type must be BIT";
            return false;
        }
        if(link.bit >= 0)
        {
            error = "bit= applies to registers, not to coils or discrete inputs";
            return false;
        }
        link.type = TypeBit;
    }
    else if(link.type == TypeBit)
    {
        if(link.bit < 0)
        {
            error = "type=BIT on a register needs bit=0..15";
            return false;
        }
        link.type = TypeUInt16;
    }
    if(link.bit >= 0 && registersFor(link.type) != 1)
    {
        error = "bit= needs a 16-bit type";
        return false;
    }
    if(output && (link.table == InputRegisters || link.table == DiscreteInputs))
    {
        error = std::string("table ") + tableName(link.table) + " is read-only; outputs use HR or COIL";
        return false;
    }
    if(static_cast<long>(link.address) + (registersFor(link.type) ? registersFor(link.type) : 1) > 65536)
    {
        error = "value extends past address 65535";
        return false;
    }
    return true;
}

/** @brief A link as readable text, for reports and errors. */
std::string describeLink(const Link& l)
{
    std::ostringstream o;
    o << l.host << ':' << l.port << " unit " << static_cast<int>(l.unit) << ' ' << tableName(l.table)
      << ' ' << l.address;
    if(!isBitTable(l.table))
        o << ' ' << typeName(l.type) << (registersFor(l.type) > 1 ? (l.order == OrderABCD ? " ABCD"
                                         : l.order == OrderCDAB ? " CDAB" : l.order == OrderBADC ? " BADC" : " DCBA") : "");
    if(l.bit >= 0)
        o << " bit " << l.bit;
    return o.str();
}

} // namespace modbus
} // namespace paras
