/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file BufferWriter.h
 * @brief BufferWriter: writes integers and bytes into a fixed-size buffer,
 *        big-endian (network order); a write that does not fit marks it failed.
 * @date Aug 7, 2026
 * @author radhika
 */

#ifndef BUFFERWRITER_H_
#define BUFFERWRITER_H_



#include <stdint.h>
#include <stddef.h>
#include "PVAStructures.h"

/**
 * @brief Writes integers and bytes into a fixed-size buffer, big-endian
 *        (network order), with bounds checking.
 *
 * Used for the small UDP messages (search, search response, beacon). A write
 * that does not fit is dropped and sets the failed state, so the caller checks
 * good() once after building the message.
 */
class BufferWriter
{
public:

    BufferWriter(uint8_t* buffer,
                 size_t length);



    bool writeU8(uint8_t);

        bool writeU16(uint16_t);

        bool writeU32(uint32_t);

        bool writeU64(uint64_t);

        bool writeBytes(const void* src,
                        size_t len);
        bool good() const;
        size_t position() const;

        const uint8_t* buffer() const;
           size_t capacity() const;

               void put8(uint8_t);

               void put16(uint16_t);

               void put32(uint32_t);

               void put64(uint64_t);

               void putBytes(const void* src,
                             size_t len);

               void writeU32(uint32_t value, Endian endian);

private:

    uint8_t* data;

    size_t size;

    size_t pos;

    bool valid;



};





#endif /* BUFFERWRITER_H_ */
