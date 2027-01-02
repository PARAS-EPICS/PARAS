/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_CA_DBR_H
#define PARAS_CA_DBR_H

/**
 * @file CADbr.h
 * @brief DBR encoding and decoding for Channel Access.
 *
 * DbrSource is a protocol-neutral snapshot of one channel: values plus the
 * alarm, time stamp, display, alarm-limit and control metadata that the
 * STS/TIME/GR/CTRL DBR families carry. The CA server fills it from a
 * PVRecord (under the record lock); this file turns it into the exact byte
 * layout of the db_access.h structs, converting to whatever DBR type the
 * client asked for.
 *
 * Layout notes (verified against db_access.h, not the protocol spec, which
 * has several errors here):
 *   - value offsets include the RISC_pad members, e.g. DBR_TIME_CHAR = 15;
 *   - DBR_CTRL_FLOAT elements are 4 bytes (the spec says 2);
 *   - GR/CTRL STRING carry only status and severity.
 */

#include "CAProtocol.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace paras {
namespace ca {

/**
 * @brief What a CA reply is built from: the channel's values, alarm, time stamp
 *        and the display, alarm and control limits, enum strings, as read from
 *        a record. encodeDbr() turns it into any DBR type the client asks for.
 */
struct DbrSource
{
    /**
     * @brief The channel's native DBR type: DBR_STRING ...
     *
     * DBR_DOUBLE (0..6).
     */
    uint16_t nativeType;

    /**
     * @brief Values.
     *
     * Numeric, enum and char channels use `numbers` (an enum value is its state
     * index); string channels use `strings`.
     */
    std::vector<double>      numbers;
    std::vector<std::string> strings;

    /** @brief Alarm: EPICS alarm status (condition) and severity. */
    int16_t status;
    int16_t severity;

    /** @brief Time stamp, EPICS epoch (1990-01-01). */
    uint32_t secPastEpoch;
    uint32_t nsec;

    /** @brief Display. precision < 0 means unknown (formatted with %g). */
    std::string units;
    int16_t precision;
    double upperDisplay, lowerDisplay;
    double upperAlarm, upperWarning, lowerWarning, lowerAlarm;
    double upperControl, lowerControl;

    /** @brief Enum state strings (at most 16 are sent). */
    std::vector<std::string> enumStrings;

    /**
     * @brief Alarm acknowledge (DBR_STSACK_STRING) and record type
     *        (DBR_CLASS_NAME).
     */
    uint16_t ackt, acks;
    std::string className;

    DbrSource();

    /** @brief Number of value elements the source holds. */
    std::size_t elementCount() const;
};

/** @brief True for the DBR types a client may request in a get or monitor. */
bool dbrReadable(uint16_t type);
/**
 * @brief True for the DBR types accepted in a put (plain types, PUT_ACKT/ACKS).
 */
bool dbrWritable(uint16_t type);

/**
 * @brief Base value type of a DBR type: DBR_STRING ...
 *
 * DBR_DOUBLE, or DBR_SHORT for the ack types. Undefined for invalid types.
 */
uint16_t dbrBaseType(uint16_t type);
/** @brief Byte offset of the value array, and size of one element. */
uint32_t dbrValueOffset(uint16_t type);
uint32_t dbrElementSize(uint16_t type);
/** @brief Payload bytes for `count` elements, padded to 8. */
uint32_t dbrPayloadSize(uint16_t type, uint32_t count);

/**
 * @brief Encode `count` elements of `src` as DBR `type` into `out`, which must
 *        hold dbrPayloadSize(type, count) bytes.
 *
 * Elements beyond src.elementCount() are zero (pre-4.13 fixed-count behaviour).
 * The whole payload, including padding, is written. Returns ECA_NORMAL, or
 * ECA_BADTYPE / ECA_NOCONVERT.
 */
uint32_t encodeDbr(uint16_t type, const DbrSource& src, uint32_t count,
                   uint8_t* out);

/**
 * @brief A decoded put: numbers (numeric, enum and char targets) or strings.
 */
struct DbrPut
{
    std::vector<double>      numbers;
    std::vector<std::string> strings;
    bool isString;
    /** @brief An empty numeric put. */
    DbrPut() : isString(false) {}
};

/**
 * @brief Decode a put payload of `len` bytes holding `count` elements of plain
 *        DBR `type`, for a channel whose native type and enum strings are in
 *        `target`.
 *
 * The result is in the channel's own representation: a string put to an enum
 * channel becomes the matching state index, a number put to a string channel
 * becomes its formatted text. Returns ECA_NORMAL, ECA_BADTYPE, ECA_BADCOUNT or
 * ECA_NOCONVERT.
 */
uint32_t decodePut(uint16_t type, uint32_t count,
                   const uint8_t* payload, std::size_t len,
                   const DbrSource& target, DbrPut& out);

/** @brief Text form of a number, as dbConvert does for a get as DBR_STRING. */
std::string formatNumber(double value, uint16_t nativeType, int precision);

/**
 * @brief Client side: decode a DBR payload of `type` with `count` elements (the
 *        inverse of encodeDbr).
 *
 * Fills `out`: nativeType = the base type, values in numbers (or strings for
 * DBR_STRING), and the family's metadata (status, severity, time stamp, units,
 * precision, limits, enum strings). Elements beyond `len` are not read.
 * ECA_NORMAL, or ECA_BADTYPE / ECA_BADCOUNT.
 */
uint32_t decodeDbr(uint16_t type, uint32_t count, const uint8_t* payload,
                   std::size_t len, DbrSource& out);

} // namespace ca
} // namespace paras

#endif
