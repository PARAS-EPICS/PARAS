// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file BufferWriter.cpp
 * @brief BufferWriter: writes integers and bytes into a fixed-size buffer,
 *        big-endian (network order); a write that does not fit marks it failed.
 *        Implements BufferWriter.h.
 * @date Aug 7, 2026
 * @author radhika
 */

#include "BufferWriter.h"
#include <string.h>

/**
 * @brief Write into `len` bytes at `b` (not owned; must outlive the writer).
 */
BufferWriter::BufferWriter(uint8_t* b,
                           size_t len)
    : data(b)
    , size(len)
    , pos(0)
    , valid(true)
{}

/**
 * @brief False once a write did not fit; the buffer then holds a truncated
 *        message.
 */
bool BufferWriter::good() const
{
    return valid;
}

/** @brief Bytes written so far. */
size_t BufferWriter::position() const
{
    return pos;
}

/** @brief One byte; past the end nothing is written and the writer fails. */
void BufferWriter::put8(uint8_t v)
{
    if(pos>=size)
    {
        valid=false;
        return;
    }

    data[pos++]=v;
}

/** @brief A 16-bit value, big-endian (network order). */
void BufferWriter::put16(uint16_t v)
{
    put8(v>>8);
    put8(v);
}

/** @brief A 32-bit value, big-endian (network order). */
void BufferWriter::put32(uint32_t v)
{
    put8(v>>24);
    put8(v>>16);
    put8(v>>8);
    put8(v);
}

/** @brief A 64-bit value, big-endian: the high 32 bits first. */
void BufferWriter::put64(uint64_t v)
{
    put32(v>>32);
    put32(v);
}

/**
 * @brief Copy `len` bytes from `src`; if they do not all fit nothing is written
 *        and the writer fails.
 */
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

/**
 * @brief Write a big-endian 32-bit value.
 *
 * @return false when it did not fit
 */
bool BufferWriter::writeU32(uint32_t value)
{
    put32(value);

    return good();
}

/**
 * @brief Write a big-endian 64-bit value.
 *
 * @return false when it did not fit
 */
bool BufferWriter::writeU64(uint64_t value)
{
    put64(value);

    return good();
}
/**
 * @brief Write one byte.
 *
 * @return false when it did not fit
 */
bool BufferWriter::writeU8(uint8_t value)
{
    put8(value);

    return good();
}

/**
 * @brief Write a big-endian 16-bit value.
 *
 * @return false when it did not fit
 */
bool BufferWriter::writeU16(uint16_t value)
{
    put16(value);

    return good();
}
/**
 * @brief Copy `len` bytes from `src`.
 *
 * @return false (and nothing written) when they do not fit
 */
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

/**
 * @brief Meant to write a 32-bit value in the given byte order.
 *
 * @warning Not implemented: the body is empty and writes nothing. Nothing calls it; use writeU32(uint32_t) (big-endian) or Serialization's writers instead.
 */
void BufferWriter::writeU32(uint32_t value, Endian endian)
{
}

/** @brief The start of the buffer written into. */
const uint8_t* BufferWriter::buffer() const
{
    return data;
}

/** @brief The buffer's size in bytes. */
size_t BufferWriter::capacity() const
{
    return size;
}
