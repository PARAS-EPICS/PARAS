/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_CA_WIRE_H
#define PARAS_CA_WIRE_H

/**
 * @file CAWire.h
 * @brief Channel Access message framing: the 16-byte header, the 24-byte
 *        extended header (CA >= 4.9), payload padding, and big-endian field
 *        access.
 *
 * Pure functions over byte buffers. No sockets, no OS calls, no records, so
 * every branch can be covered by host unit tests.
 */

#include <cstddef>
#include <cstdint>

namespace paras {
namespace ca {

const std::size_t kHeaderSize         = 16;
const std::size_t kExtendedHeaderSize = 24;
/** @brief Largest payload / count that fit the standard header. */
const uint32_t kMaxSmallPayload = 0x3FF0;   ///< 16368: the pre-4.9 limit
const uint32_t kMaxSmallCount   = 0xFFFF;

/**
 * @brief A CA message header, decoded: command, payload size, data type, count
 *        and the two parameters.
 */
struct Header
{
    uint16_t command;
    uint32_t payloadSize;   ///< real size, after extended-header decode
    uint16_t dataType;
    uint32_t dataCount;     ///< real count, after extended-header decode
    uint32_t parameter1;
    uint32_t parameter2;
    bool     extended;      ///< set by decodeHeader(): it used the 24-byte form

    /** @brief A zero header. */
    Header()
        : command(0), payloadSize(0), dataType(0), dataCount(0),
          parameter1(0), parameter2(0), extended(false)
    {
    }
};

/** @brief Why decodeHeader() could not return a header. */
enum DecodeStatus
{
    DECODE_NEED_MORE  = 0,   ///< not enough bytes yet for the header
    DECODE_BAD_SIZE   = -1,  ///< declared payload larger than maxPayload
    DECODE_BAD_ALIGN  = -2,  ///< payload size not a multiple of 8 (TCP only)
    DECODE_EXT_DENIED = -3   ///< extended form from a peer below CA 4.9
};

/**
 * @brief Decode one header from `in`.
 *   > 0 : header bytes consumed (16 or 24); `out` is filled
 *   DECODE_*: see above; `out` is unspecified
 * `peerMinor` is the minor version negotiated so far (0 = unknown, accept
 * the extended form). `maxPayload` bounds the declared payload size.
 * `requireAlignment` rejects payload sizes that are not multiples of 8, as
 * required on TCP circuits; UDP datagrams are checked by the caller.
 */
int decodeHeader(const uint8_t* in, std::size_t len, Header& out,
                 uint16_t peerMinor, uint32_t maxPayload,
                 bool requireAlignment);

/**
 * @brief True when `h` needs the 24-byte form (payload or count too large).
 */
bool needsExtendedHeader(const Header& h);

/**
 * @brief Encode `h` into `out` (room for 24 bytes).
 *
 * Uses the standard form unless needsExtendedHeader(h). Returns the bytes
 * written (16 or 24), or 0 if the extended form is needed but `peerMinor` < 9
 * (the caller must then refuse the request, e.g. with ECA_TOLARGE).
 */
std::size_t encodeHeader(const Header& h, uint16_t peerMinor, uint8_t* out);

/** @brief Round up to a multiple of 8 (CA payload alignment). */
inline uint32_t pad8(uint32_t n) { return (n + 7u) & ~7u; }

/** @brief Big-endian field access. */
inline uint16_t load16(const uint8_t* p)
{
    return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | p[1]);
}
/** @brief A big-endian 32-bit value. */
inline uint32_t load32(const uint8_t* p)
{
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8)  |  static_cast<uint32_t>(p[3]);
}
/** @brief Store a 16-bit value big-endian. */
inline void store16(uint8_t* p, uint16_t v)
{
    p[0] = static_cast<uint8_t>(v >> 8);
    p[1] = static_cast<uint8_t>(v);
}
/** @brief Store a 32-bit value big-endian. */
inline void store32(uint8_t* p, uint32_t v)
{
    p[0] = static_cast<uint8_t>(v >> 24);
    p[1] = static_cast<uint8_t>(v >> 16);
    p[2] = static_cast<uint8_t>(v >> 8);
    p[3] = static_cast<uint8_t>(v);
}
void storeFloat(uint8_t* p, float v);
void storeDouble(uint8_t* p, double v);
float loadFloat(const uint8_t* p);
double loadDouble(const uint8_t* p);

/**
 * @brief Copy a NUL-terminated string out of a payload of `len` bytes.
 *
 * Fails (returns false) if no NUL lies within the payload or the string does
 * not fit `outSize` including its NUL.
 */
bool readPayloadString(const uint8_t* payload, std::size_t len,
                       char* out, std::size_t outSize);

} // namespace ca
} // namespace paras

#endif
