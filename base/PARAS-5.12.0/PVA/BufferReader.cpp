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

/**
 * @brief Read `len` bytes at `b`; the reader does not copy or own them, so they
 *        must stay alive while it is used.
 */
BufferReader::BufferReader(const uint8_t* b,
                           size_t len)
    : data(b)
    , size(len)
    , pos(0)
    , valid(true)
{}

/**
 * @brief False once a read or skip went past the end; every later read then
 *        returns 0.
 */
bool BufferReader::good() const
{
    return valid;
}

/** @brief Bytes left to read. */
size_t BufferReader::remaining() const
{
    return size-pos;
}

/** @brief One byte; 0 and the failed state past the end. */
uint8_t BufferReader::get8()
{
    if(pos>=size)
    {
        valid=false;
        return 0;
    }

    return data[pos++];
}

/** @brief A 16-bit value, big-endian (network order). */
uint16_t BufferReader::get16()
{
    uint16_t v=0;

    v |= get8()<<8;
    v |= get8();

    return v;
}

/** @brief A 16-bit value in the given byte order. */
uint16_t BufferReader::get16(Endian endian)
{
    return endian == Endian::Little
         ? getLE16()
         : get16();
}

/** @brief A 16-bit value, little-endian. */
uint16_t BufferReader::getLE16()
{
    uint16_t v = 0;

    v |= get8();
    v |= static_cast<uint16_t>(get8()) << 8;

    return v;
}



/** @brief A 32-bit value, big-endian (network order). */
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

/** @brief A 64-bit value, big-endian: the high 32 bits first. */
uint64_t BufferReader::get64()
{
    uint64_t hi=get32();
    uint64_t lo=get32();

    return (hi<<32)|lo;
}

/**
 * @brief Copy `len` bytes to `dst`; past the end nothing is copied and the
 *        reader fails.
 */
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

/** @brief Skip `len` bytes; past the end the reader fails. */
void BufferReader::skip(size_t len)
{
    pos+=len;

    if(pos>size)
        valid=false;
}

/** @brief Bytes read so far (the offset of the next byte). */
size_t BufferReader::position() const
{
    return pos;
}

/**
 * @brief Read a big-endian 32-bit value.
 *
 * @return false when the data ended
 */
bool BufferReader::readU32(uint32_t& value)
{
    value = get32();

    return good();
}

/**
 * @brief Read a big-endian 16-bit value.
 *
 * @return false when the data ended
 */
bool BufferReader::readU16(uint16_t& value)
{
    value = get16();

    return good();
}

/**
 * @brief Read one byte.
 *
 * @return false when the data ended
 */
bool BufferReader::readU8(uint8_t& value)
{
    value = get8();

    return good();
}

/**
 * @brief Read a big-endian 64-bit value.
 *
 * @return false when the data ended
 */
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

