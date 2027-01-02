// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file BufferReader.cpp
 * @brief Byte order of the message being decoded.
 *
 * Implements BufferReader.h.
 * @date Aug 7, 2026
 * @author radhika
 */

#include "BufferReader.h"
#include <string.h>

BufferReader::BufferReader(const uint8_t* b,
                           size_t len)
    : data(b)
    , size(len)
    , pos(0)
    , valid(true)
{}

bool BufferReader::good() const
{
    return valid;
}

size_t BufferReader::remaining() const
{
    return size-pos;
}

uint8_t BufferReader::get8()
{
    if(pos>=size)
    {
        valid=false;
        return 0;
    }

    return data[pos++];
}

uint16_t BufferReader::get16()
{
    uint16_t v=0;

    v |= get8()<<8;
    v |= get8();

    return v;
}

uint16_t BufferReader::get16(Endian endian)
{
    return endian == Endian::Little
         ? getLE16()
         : get16();
}

uint16_t BufferReader::getLE16()
{
    uint16_t v = 0;

    v |= get8();
    v |= static_cast<uint16_t>(get8()) << 8;

    return v;
}



uint32_t BufferReader::get32()
{
    uint32_t v=0;

    v |= uint32_t(get8())<<24;
    v |= uint32_t(get8())<<16;
    v |= uint32_t(get8())<<8;
    v |= uint32_t(get8());

    return v;
}
/**
 * @brief A 32-bit value in the given byte order (0 and a failed state past the
 *        end).
 */
uint32_t BufferReader::get32(Endian endian)
{
    if(endian == Endian::Little)
    {
        uint32_t v = 0;

        v |= uint32_t(get8());
        v |= uint32_t(get8()) << 8;
        v |= uint32_t(get8()) << 16;
        v |= uint32_t(get8()) << 24;

        return v;
    }

    return get32();
}

uint64_t BufferReader::get64()
{
    uint64_t hi=get32();
    uint64_t lo=get32();

    return (hi<<32)|lo;
}

void BufferReader::getBytes(void* dst,
                            size_t len)
{
    if(pos+len>size)
    {
        valid=false;
        return;
    }

    memcpy(dst,data+pos,len);

    pos+=len;
}

void BufferReader::skip(size_t len)
{
    pos+=len;

    if(pos>size)
        valid=false;
}

size_t BufferReader::position() const
{
    return pos;
}

bool BufferReader::readU32(uint32_t& value)
{
    value = get32();

    return good();
}

bool BufferReader::readU16(uint16_t& value)
{
    value = get16();

    return good();
}

bool BufferReader::readU8(uint8_t& value)
{
    value = get8();

    return good();
}

bool BufferReader::readU64(uint64_t& value)
{
    value = get64();

    return good();
}

/** @brief Copy len bytes, or fail without reading past the end. */
bool BufferReader::readBytes(void* dst,
                             size_t len)
{
    if(pos + len > size)
    {
        valid = false;
        return false;
    }

    memcpy(dst, data + pos, len);

    pos += len;

    return true;
}

