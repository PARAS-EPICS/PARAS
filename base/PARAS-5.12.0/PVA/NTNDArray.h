/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PVA_NTNDARRAY_H
#define PVA_NTNDARRAY_H

/**
 * @file NTNDArray.h
 * @brief EPICS normative type NTNDArray (epics:nt/NTNDArray:1.0): N-dimensional
 *        detector data such as camera images, as served by areaDetector and
 *        shown by image viewers.
 *
 *   union value               one typed array: ubyteValue, ushortValue, ...
 *   codec_t codec             name (empty = uncompressed), any parameters
 *   long compressedSize, uncompressedSize
 *   dimension_t[] dimension   size, offset, fullSize, binning, reverse
 *   int uniqueId
 *   time_t dataTimeStamp
 *   NTAttribute[] attribute   name, any value, descriptor, sourceType, source
 *   string descriptor
 *   alarm_t alarm, time_t timeStamp, display_t display
 *
 * Dimension 0 varies fastest (for an image: dimension[0] = width).
 * Element data are kept little-endian in the value union (PVValue RawArray),
 * so frames are stored and sent without per-pixel conversion.
 */

#include <stdint.h>
#include <string>
#include <vector>

#include "PVValue.h"
#include "TypeDef.h"

namespace ntndarray {

/**
 * @brief Builds the complete epics:nt/NTNDArray:1.0 type (offsets assigned).
 */
void buildType(TypeDef& type);

/**
 * @brief Gives every field of `type` its default value in `value` (zero, empty
 *        string, empty array, no union member, empty variant), so the complete
 *        structure can be serialized.
 */
void initValue(const TypeDef& type, PVValue& value);

/**
 * @brief EPICS FTVL name (UCHAR, CHAR, SHORT, USHORT, LONG, ULONG, INT64,
 *        UINT64, FLOAT, DOUBLE) to pvData element code.
 */
bool elementFromFtvl(const std::string& ftvl, uint8_t& elementCode);

/**
 * @brief Union member carrying arrays of `elementCode` ("ubyteValue", ...);
 *        nullptr for an unknown code.
 */
const char* unionMember(uint8_t elementCode);

/**
 * @brief One NDAttribute of a frame: name, value, description and where it came
 *        from (as areaDetector's NDAttribute).
 */
struct Attribute
{
    std::string name;
    PVValue::Node value;      ///< scalar or array node; None = empty
    std::string descriptor;
    int32_t sourceType;       ///< 0 driver, 1 param, 2 EPICS PV, 3 function
    std::string source;
    /** @brief An empty attribute from the driver (sourceType 0). */
    Attribute() : sourceType(0) {}
};

/**
 * @brief One image (or N-dimensional frame) to publish as an NTNDArray: the
 *        data, its dimensions, id, time, codec and attributes.
 *
 * The data is not copied until setFrame() puts it into the record's value; it
 * must stay valid until then.
 */
struct Frame
{
    uint8_t elementCode;            ///< pvData element code
    const void* data;               ///< little-endian elements
    std::size_t bytes;
    std::vector<int32_t> dims;      ///< dimension sizes, fastest first
    int32_t uniqueId;
    int64_t secondsPastEpoch;       ///< POSIX time of acquisition
    int32_t nanoseconds;
    std::string codec;              ///< empty = uncompressed
    std::vector<Attribute> attributes;
    /**
     * @brief An empty uncompressed frame of unsigned bytes (element code 0x24).
     */
    Frame() : elementCode(0x24), data(0), bytes(0), uniqueId(0),
              secondsPastEpoch(0), nanoseconds(0) {}
};

/**
 * @brief Writes a frame into an NTNDArray value: value union, codec, compressed
 *        and uncompressed size, dimensions, uniqueId, dataTimeStamp and
 *        timeStamp, and attributes.
 *
 * Returns false if the element code is unknown or, for an uncompressed frame,
 * the element count differs from the product of dims.
 */
bool setFrame(PVValue& value, const Frame& frame);

/** @brief Element count of the value union; 0 when no member is selected. */
std::size_t elementCount(const PVValue& value);

/** @brief Product of dimension[].size; 0 without dimensions. */
std::size_t dimensionProduct(const PVValue& value);

} // namespace ntndarray

#endif
