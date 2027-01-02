/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file Serialization.h
 * @brief Changed set describing `after` relative to `before`: the bit of every
 *        leaf field (scalar, array, union, variant, structure array) whose
 *        value differs.
 * @date Aug 7, 2026
 * @author radhika
 */

#ifndef SERIALIZATION_H_
#define SERIALIZATION_H_



#include <stdint.h>
#include <string>
#include <vector>

#include "BufferReader.h"
#include "BufferWriter.h"
#include "PVAStructures.h"
#include "PVABeacon.h"
#include "NTScalar.h"
#include "BitSet.h"
#include "TypeDef.h"
#include "PVValue.h"

/**
 * @brief Encoding and decoding of pvAccess data: integers in either byte order,
 *        sizes, strings, GUIDs, headers, and whole values (structures, arrays,
 *        unions) with their field descriptions and changed-bits.
 *
 * All functions are static and report failure by returning false (the data
 * ended, or the value did not fit).
 */
class Serialization
{
public:

	static Endian getEndian(uint8_t flags);

    /* Primitive Types */

    static bool read(BufferReader& in, uint8_t& value);
    static bool read(BufferReader& in, uint16_t& value);
    static bool read(BufferReader& in, uint32_t& value);
    static bool read(BufferReader& in, uint64_t& value);

    static bool write(BufferWriter& out, uint8_t value);
    static bool write(BufferWriter& out, uint16_t value);
    static bool write(BufferWriter& out, uint32_t value);
    static bool write(BufferWriter& out, uint64_t value);

    static bool read(BufferReader& in,int32_t& value);

    static bool write(BufferWriter& out,int32_t value);
    static bool write(BufferWriter& out,
                              double value);
    static bool write(BufferWriter& out,
                              int64_t value);
    /* Arrays */

    static bool readBytes(BufferReader& in,
                          void* dst,
                          size_t len);

    static bool writeBytes(BufferWriter& out,
                           const void* src,
                           size_t len);


    /* Variable-length size */

    static bool readSize(BufferReader& in,
                         uint32_t& value);

    static bool writeSize(BufferWriter& out,
                          uint32_t value);


    /* Strings */

    static bool readString(BufferReader& in,
                           std::string& str);

    static bool writeString(BufferWriter& out,
                            const std::string& str);

    static bool readString(BufferReader& in,
                           char* dst,
                           size_t maxlen);
    static bool readLE32(
        BufferReader& in,
        uint32_t& value);
   static  bool readLEInt32(BufferReader& in, int32_t& v);
   static bool readLE16(BufferReader& reader,
		    uint16_t& value);

    static bool writeLEInt32(BufferWriter& out,int32_t value);
    static bool writeLEInt64(BufferWriter& out,int64_t value);
    static bool writeLEDouble(BufferWriter& out,double value);


    /* GUID */

    static bool readGUID(BufferReader& in,
                         uint8_t guid[12]);

    static bool writeGUID(BufferWriter& out,
                          const uint8_t guid[12]);


    /* Protocol structures */

    static bool read(BufferReader& in,
                     PVAHeader& hdr);

    static bool write(BufferWriter& out,
                      const PVAHeader& hdr);

    static bool read(BufferReader& in,
                     PVABeacon& beacon);

    static bool write(BufferWriter& out,
                      const PVABeacon& beacon);

    static bool writeNTScalar(
           BufferWriter& out,
           const NTScalar& value);
    static bool writeNTScalarBE(
              BufferWriter& out,
              const NTScalar& value);
    static bool writeNTScalarStructure(BufferWriter& out);


    static bool read(BufferReader& in,
                uint16_t& value,
                Endian endian);

    static bool read(BufferReader& in,
                uint32_t& value,
                Endian endian);

    static bool read(BufferReader& in,
                uint64_t& value,
                Endian endian);

    static bool write(BufferWriter& out,
                 uint16_t value,
                 Endian endian);

    static bool write(BufferWriter& out,
                 uint32_t value,
                 Endian endian);

    static bool write(BufferWriter& out,
                 uint64_t value,
                 Endian endian);

    static bool write(BufferWriter& out,
                     int64_t value,
                     Endian endian);

    static bool write(BufferWriter& out,
            int32_t value, Endian endian);
    static bool writeBitSet(
        BufferWriter& out,
        const uint8_t* data,
        size_t size);

    static bool writeBitSet(
        BufferWriter& out,
        const BitSet& bitset);

    static bool writeNTScalar(
           BufferWriter& out,
           const NTScalar& value,
           const BitSet& changed);
static bool writeFieldDesc(
	    BufferWriter& out,
	    const TypeDef::Field* field);
static bool buildChangedBitSet(
        const TypeDef& type,
        BitSet& changed);

/**
 * @brief Changed set describing `after` relative to `before`: the bit of every
 *        leaf field (scalar, array, union, variant, structure array) whose
 *        value differs.
 *
 * Structures themselves are never marked; their leaves are. Bits are OR-ed into
 * `changed`, which is not cleared first.
 *
 * Used to publish what a PUT really changed: record processing may update
 * alarm, timeStamp and other fields the client never wrote.
 */
static bool buildDiffBitSet(
        const TypeDef& type,
        const PVValue& before,
        const PVValue& after,
        BitSet& changed);
static bool writePVValue(
    BufferWriter& out,
    const TypeDef& type,
    const NTScalar& value,
    const BitSet& changed);

static bool writePVField(
    BufferWriter& out,
    const TypeDef::Field* field,
    const NTScalar& value,
    const BitSet& changed,
    const std::string& path);

static bool writeNTScalarField(
    BufferWriter& out,
    const TypeDef::Field* field,
    const NTScalar& value,
    const std::string& path);

static bool writeGenericPVValue(
    BufferWriter& out,
    const TypeDef& type,
    const PVValue& value,
    const BitSet& changed);

static bool writeGenericPVField(
    BufferWriter& out,
    const TypeDef::Field* field,
    const PVValue& value,
    const BitSet& changed,
    const std::string& path);

static bool readBitSet(
    BufferReader& in,
    BitSet& bitset);

static bool readGenericPVValue(
    BufferReader& in,
    const TypeDef& type,
    const BitSet& changed,
    PVValue& value);
static bool readGenericPVStructureNode(
    BufferReader& in,
    const TypeDef::Field* field,
    PVValue::Node& node);

static bool readGenericPVField(
    BufferReader& in,
    const TypeDef::Field* field,
    const BitSet& changed,
    PVValue& value,
    const std::string& path);

static bool readGenericPVLeaf(
    BufferReader& in,
    const TypeDef::Field* field,
    PVValue& value,
    const std::string& path);


};



#endif /* SERIALIZATION_H_ */
