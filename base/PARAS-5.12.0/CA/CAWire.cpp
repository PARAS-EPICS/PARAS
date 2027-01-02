// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file CAWire.cpp
 * @brief Channel Access message framing: the 16-byte header, the 24-byte
 *        extended header (CA >= 4.9), payload padding, and big-endian field
 *        access.
 *
 * Implements CAWire.h.
 */
#include "CAWire.h"
#include "CAProtocol.h"

#include <cstring>

namespace paras {
namespace ca {

/**
 * @brief The CA header is big-endian ("network order").
 *
 * With payload size 0xFFFF and count 0 it is the extended form: two more 32-bit
 * words give the real payload size and count (for arrays larger than 64 KiB).
 */
int decodeHeader(const uint8_t* in, std::size_t len, Header& out,
                 uint16_t peerMinor, uint32_t maxPayload,
                 bool requireAlignment)
{
    if(len < kHeaderSize)
        return DECODE_NEED_MORE;

    out.command    = load16(in);
    out.payloadSize = load16(in + 2);
    out.dataType   = load16(in + 4);
    out.dataCount  = load16(in + 6);
    out.parameter1 = load32(in + 8);
    out.parameter2 = load32(in + 12);
    out.extended   = false;

    std::size_t consumed = kHeaderSize;

    /* Extended form: payload size 0xFFFF and data count 0, followed by the
     * real 32-bit payload size and count. */
    if(out.payloadSize == 0xFFFFu && out.dataCount == 0)
    {
        if(peerMinor != 0 && peerMinor < kMinorExtendedHeader)
            return DECODE_EXT_DENIED;
        if(len < kExtendedHeaderSize)
            return DECODE_NEED_MORE;
        out.payloadSize = load32(in + 16);
        out.dataCount   = load32(in + 20);
        out.extended    = true;
        consumed = kExtendedHeaderSize;
    }

    if(out.payloadSize > maxPayload)
        return DECODE_BAD_SIZE;
    if(requireAlignment && (out.payloadSize & 7u) != 0)
        return DECODE_BAD_ALIGN;

    return static_cast<int>(consumed);
}

bool needsExtendedHeader(const Header& h)
{
    /* 0xFFFF as a payload size would itself read as the extended marker. */
    return h.payloadSize > kMaxSmallPayload || h.dataCount > kMaxSmallCount;
}

/**
 * @brief A CA header: 16 bytes, or the extended form (payload size and count in
 *        32 bits) when they do not fit 16 bits and the peer supports it.
 */
std::size_t encodeHeader(const Header& h, uint16_t peerMinor, uint8_t* out)
{
    store16(out, h.command);
    store16(out + 4, h.dataType);
    store32(out + 8, h.parameter1);
    store32(out + 12, h.parameter2);

    if(!needsExtendedHeader(h))
    {
        store16(out + 2, static_cast<uint16_t>(h.payloadSize));
        store16(out + 6, static_cast<uint16_t>(h.dataCount));
        return kHeaderSize;
    }

    if(peerMinor < kMinorExtendedHeader)
        return 0;

    store16(out + 2, 0xFFFFu);
    store16(out + 6, 0);
    store32(out + 16, h.payloadSize);
    store32(out + 20, h.dataCount);
    return kExtendedHeaderSize;
}

/** @brief A float, big-endian IEEE 754. */
void storeFloat(uint8_t* p, float v)
{
    uint32_t bits;
    std::memcpy(&bits, &v, sizeof bits);
    store32(p, bits);
}

/** @brief A double, big-endian IEEE 754. */
void storeDouble(uint8_t* p, double v)
{
    uint64_t bits;
    std::memcpy(&bits, &v, sizeof bits);
    store32(p, static_cast<uint32_t>(bits >> 32));
    store32(p + 4, static_cast<uint32_t>(bits));
}

/** @brief A big-endian IEEE 754 float. */
float loadFloat(const uint8_t* p)
{
    const uint32_t bits = load32(p);
    float v;
    std::memcpy(&v, &bits, sizeof v);
    return v;
}

/** @brief A big-endian IEEE 754 double. */
double loadDouble(const uint8_t* p)
{
    const uint64_t bits = (static_cast<uint64_t>(load32(p)) << 32) | load32(p + 4);
    double v;
    std::memcpy(&v, &bits, sizeof v);
    return v;
}

bool readPayloadString(const uint8_t* payload, std::size_t len,
                       char* out, std::size_t outSize)
{
    if(outSize == 0)
        return false;
    const void* nul = std::memchr(payload, 0, len);
    if(nul == 0)
        return false;
    const std::size_t n = static_cast<const uint8_t*>(nul) - payload;
    if(n + 1 > outSize)
        return false;
    std::memcpy(out, payload, n + 1);
    return true;
}

} // namespace ca
} // namespace paras
