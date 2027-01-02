// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file StreamChecksum.cpp
 * @brief StreamDevice checksums (%\<name>): the value over the message bytes
 *        before the checksum, and its width in bytes.
 *
 * How a checksum is written into the message (binary, or hex text with the '0'
 * flag) is in StreamFormat.cpp.
 */
#include "StreamProtocol.h"

#include <cstdlib>

namespace paras {
namespace stream {

namespace {

typedef const unsigned char* Bytes;

/** @brief The sum of the bytes. */
uint32_t byteSum(Bytes d, std::size_t n)
{
    uint32_t s = 0;
    for(std::size_t i = 0; i < n; ++i)
        s += d[i];
    return s;
}

/** @brief The XOR of the bytes. */
uint32_t byteXor(Bytes d, std::size_t n)
{
    uint32_t s = 0;
    for(std::size_t i = 0; i < n; ++i)
        s ^= d[i];
    return s;
}

/** @brief CRC-8, polynomial 0x07, initial 0. */
uint32_t crc8(Bytes d, std::size_t n)
{
    uint8_t c = 0;
    for(std::size_t i = 0; i < n; ++i)
    {
        c ^= d[i];
        for(int bit = 0; bit < 8; ++bit)
            c = static_cast<uint8_t>(c & 0x80 ? (c << 1) ^ 0x07 : c << 1);
    }
    return c;
}

/** @brief CRC-16/CCITT-FALSE: polynomial 0x1021, initial 0xFFFF. */
uint32_t ccitt16(Bytes d, std::size_t n)
{
    uint16_t c = 0xFFFF;
    for(std::size_t i = 0; i < n; ++i)
    {
        c ^= static_cast<uint16_t>(d[i] << 8);
        for(int bit = 0; bit < 8; ++bit)
            c = static_cast<uint16_t>(c & 0x8000 ? (c << 1) ^ 0x1021 : c << 1);
    }
    return c;
}

/** @brief CRC-16/IBM, reflected (polynomial 0xA001), from `initial`. */
uint16_t crc16Reflected(Bytes d, std::size_t n, uint16_t initial)
{
    uint16_t c = initial;
    for(std::size_t i = 0; i < n; ++i)
    {
        c ^= d[i];
        for(int bit = 0; bit < 8; ++bit)
            c = static_cast<uint16_t>(c & 1 ? (c >> 1) ^ 0xA001 : c >> 1);
    }
    return c;
}

/**
 * @brief Modbus ASCII LRC over pairs of hex digits ("01A3" is bytes 0x01 0xA3).
 */
uint32_t hexPairSum(const std::string& data)
{
    uint32_t s = 0;
    for(std::size_t i = 0; i + 1 < data.size(); i += 2)
        s += static_cast<uint32_t>(std::strtoul(data.substr(i, 2).c_str(), 0, 16));
    return s;
}

/**
 * @brief Two's complement of the low byte: what makes the byte sum come to 0.
 */
uint32_t negated(uint32_t s)
{
    return (0x100 - (s & 0xFF)) & 0xFF;
}

} // namespace

/**
 * @brief The checksums of StreamDevice's %<...>: sum/sum8/16/32, xor, nsum,
 *        negsum/lrc, hexlrc, crc8, ccitt16, crc16, modbus (from 0xFFFF, sent
 *        low byte first) ...; bytes is its size on the wire.
 */
bool checksum(const std::string& name, const std::string& data, uint32_t& sum, int& bytes)
{
    Bytes d = reinterpret_cast<Bytes>(data.data());
    const std::size_t n = data.size();
    bytes = 1;
    if(name == "sum" || name == "sum8")
        sum = byteSum(d, n) & 0xFF;
    else if(name == "sum16")
        sum = byteSum(d, n) & 0xFFFF, bytes = 2;
    else if(name == "sum32")
        sum = byteSum(d, n), bytes = 4;
    else if(name == "xor" || name == "xor8")
        sum = byteXor(d, n);
    else if(name == "nsum" || name == "notsum")
        sum = ~byteSum(d, n) & 0xFF;
    else if(name == "negsum" || name == "-sum" || name == "lrc")
        sum = negated(byteSum(d, n));
    else if(name == "hexlrc")
        sum = negated(hexPairSum(data));
    else if(name == "crc8")
        sum = crc8(d, n);
    else if(name == "ccitt16")
        sum = ccitt16(d, n), bytes = 2;
    else if(name == "crc16")
        sum = crc16Reflected(d, n, 0x0000), bytes = 2;
    else if(name == "modbus")
    {
        /* Modbus RTU: from 0xFFFF, sent low byte first. */
        const uint16_t c = crc16Reflected(d, n, 0xFFFF);
        sum = static_cast<uint32_t>(((c & 0xFF) << 8) | (c >> 8));
        bytes = 2;
    }
    else
        return false;
    return true;
}

} // namespace stream
} // namespace paras
