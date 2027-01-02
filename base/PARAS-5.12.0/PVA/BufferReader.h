/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file BufferReader.h
 * @brief Byte order of the message being decoded.
 * @date Aug 7, 2026
 * @author radhika
 */

#ifndef BUFFERREADER_H_
#define BUFFERREADER_H_


#include <stdint.h>
#include <stddef.h>
#include "PVAStructures.h"

/**
 * @brief Reads integers and bytes from a received buffer, with bounds checking.
 *
 * A read past the end does not crash: it returns 0 and sets the failed state,
 * which good() reports, so a parser can read a whole message and check once at
 * the end. get16/get32/get64 are big-endian; the Endian overloads follow the
 * message's byte order (pvAccess messages say theirs in the header flags).
 */
class BufferReader
{
public:

    BufferReader(const uint8_t* buffer,
                 size_t length);



    	bool readU8(uint8_t&);
        bool readU16(uint16_t&);
        bool readU32(uint32_t&);
        bool readU64(uint64_t&);
        uint16_t getLE16();

        bool readBytes(void* dst,
                       size_t len);

    void getBytes(void* dst,
                  size_t len);

    void skip(size_t len);

    size_t position() const;
    bool good() const;
    size_t remaining() const;

    /**
     * @brief Byte order of the message being decoded.
     *
     * The "LE" readers of Serialization and pvawire decode multi-byte values in
     * this order, so a handler marks its reader with the order declared in the
     * message header (flags bit 7) and every value is read correctly. Default:
     * little-endian.
     */
    void setByteOrder(Endian order) { order_ = order; }
    /**
     * @brief Byte order of the message being decoded (set with setByteOrder()).
     */
    Endian byteOrder() const { return order_; }

           uint8_t  get8();

           uint16_t get16();

           uint32_t get32();

           uint64_t get64();

           uint16_t get16(Endian endian);
           uint32_t get32(Endian endian);


private:

    const uint8_t* data;

    size_t size;
    Endian order_ = Endian::Little;

    size_t pos;

    bool valid;




};





#endif /* BUFFERREADER_H_ */
