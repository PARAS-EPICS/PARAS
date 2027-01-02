// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file BufferWriter.cpp
 * @brief BufferWriter: appends pvAccess wire data (integers, sizes, strings) to
 *        a byte vector in the connection's byte order. Implements
 *        BufferWriter.h.
 * @date Aug 7, 2026
 * @author radhika
 */

#include "BufferWriter.h"
#include <string.h>

BufferWriter::BufferWriter(uint8_t* b,
                           size_t len)
    : data(b)
    , size(len)
    , pos(0)
    , valid(true)
{}

bool BufferWriter::good() const
{
    return valid;
}

size_t BufferWriter::position() const
{
    return pos;
}

void BufferWriter::put8(uint8_t v)
{
    if(pos>=size)
    {
        valid=false;
        return;
    }

    data[pos++]=v;
}

void BufferWriter::put16(uint16_t v)
{
    put8(v>>8);
    put8(v);
}

void BufferWriter::put32(uint32_t v)
{
    put8(v>>24);
    put8(v>>16);
    put8(v>>8);
    put8(v);
}

void BufferWriter::put64(uint64_t v)
{
    put32(v>>32);
    put32(v);
}

void BufferWriter::putBytes(const void* src,
                            size_t len)
{
    if(pos+len>size)
    {
        valid=false;
        return;
    }

    memcpy(data+pos,src,len);

    pos+=len;
}

bool BufferWriter::writeU32(uint32_t value)
{
    put32(value);

    return good();
}

bool BufferWriter::writeU64(uint64_t value)
{
    put64(value);

    return good();
}
bool BufferWriter::writeU8(uint8_t value)
{
    put8(value);

    return good();
}

bool BufferWriter::writeU16(uint16_t value)
{
    put16(value);

    return good();
}
bool BufferWriter::writeBytes(const void* src, size_t len)
{
    if(pos + len > size) {
        valid = false;
        return false;
    }

    memcpy(data + pos, src, len);
    pos += len;

    return true;
}

void BufferWriter::writeU32(uint32_t value, Endian endian)
{
}

const uint8_t* BufferWriter::buffer() const
{
    return data;
}

size_t BufferWriter::capacity() const
{
    return size;
}
