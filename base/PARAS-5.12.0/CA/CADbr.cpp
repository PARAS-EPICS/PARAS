// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file CADbr.cpp
 * @brief DBR encoding and decoding (CADbr.h): value offsets and element sizes
 *        of the db_access.h structs (the tables below), conversion between the
 *        record's type and the DBR type the client asked for (saturating, as
 *        EPICS does, when a number does not fit), and the STS/TIME/GR/CTRL
 *        metadata blocks.
 */
#include "CADbr.h"
#include "CAWire.h"

#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

namespace paras {
namespace ca {

namespace {

/**
 * @brief The five DBR families, in the order of the DBR type numbers: plain
 *        value, STS (with alarm), TIME (with time stamp), GR (graphic limits)
 *        and CTRL (control limits).
 */
enum Family { FAM_PLAIN = 0, FAM_STS = 1, FAM_TIME = 2, FAM_GR = 3, FAM_CTRL = 4 };

/**
 * @brief Value offsets by family and base type, from the db_access.h structs.
 *
 * Base order: STRING SHORT FLOAT ENUM CHAR LONG DOUBLE.
 */
const uint16_t kOffset[5][7] = {
    {  0,  0,  0,   0,  0,  0,  0 },   // plain
    {  4,  4,  4,   4,  5,  4,  8 },   // STS:  char has RISC_pad, double RISC_pad(4)
    { 12, 14, 12,  14, 15, 12, 16 },   // TIME: short/enum/char/double padded
    {  4, 24, 40, 422, 19, 36, 64 },   // GR
    {  4, 28, 48, 422, 21, 44, 80 }    // CTRL
};
const uint8_t kElement[7] = { 40, 2, 4, 2, 1, 4, 8 };

/** @brief The family of a DBR type (DBR_TIME_DOUBLE is TIME). */
inline Family familyOf(uint16_t type)  { return static_cast<Family>(type / 7); }
/**
 * @brief The base type of a DBR type: STRING, SHORT, FLOAT, ENUM, CHAR, LONG or
 *        DOUBLE (0..6).
 */
inline uint16_t baseOf(uint16_t type)  { return static_cast<uint16_t>(type % 7); }

/**
 * @brief Converting to a smaller type (DBR_SHORT, DBR_CHAR): clamp to its
 *        range, as EPICS's conversion routines do, instead of wrapping around.
 */
template<typename T>
T saturate(double v)
{
    if(std::isnan(v))
        return 0;
    const double lo = static_cast<double>(std::numeric_limits<T>::min());
    const double hi = static_cast<double>(std::numeric_limits<T>::max());
    if(v <= lo) return std::numeric_limits<T>::min();
    if(v >= hi) return std::numeric_limits<T>::max();
    return static_cast<T>(v);   // truncation toward zero, as dbConvert does
}

/**
 * @brief A double as a float, out-of-range values becoming plus or minus
 *        infinity.
 */
float toFloat(double v)
{
    const double m = static_cast<double>(std::numeric_limits<float>::max());
    if(v > m)  return std::numeric_limits<float>::infinity();
    if(v < -m) return -std::numeric_limits<float>::infinity();
    return static_cast<float>(v);
}

/** @brief Write one numeric element of base type `base` at `p`. */
void storeNumber(uint8_t* p, uint16_t base, double v)
{
    switch(base)
    {
    case DBR_SHORT:  store16(p, static_cast<uint16_t>(saturate<int16_t>(v))); break;
    case DBR_ENUM:   store16(p, saturate<uint16_t>(v)); break;
    case DBR_CHAR:   p[0] = saturate<uint8_t>(v); break;
    case DBR_LONG:   store32(p, static_cast<uint32_t>(saturate<int32_t>(v))); break;
    case DBR_FLOAT:  storeFloat(p, toFloat(v)); break;
    default:         storeDouble(p, v); break;   // DBR_DOUBLE
    }
}

/**
 * @brief One value of base type `base` from a big-endian payload, as a double.
 */
double loadNumber(const uint8_t* p, uint16_t base)
{
    switch(base)
    {
    case DBR_SHORT:  return static_cast<int16_t>(load16(p));
    case DBR_ENUM:   return load16(p);
    case DBR_CHAR:   return p[0];
    case DBR_LONG:   return static_cast<int32_t>(load32(p));
    case DBR_FLOAT:  return loadFloat(p);
    default:         return loadDouble(p);   // DBR_DOUBLE
    }
}

/**
 * @brief Copy text into a fixed field of `size` bytes, NUL-terminated, rest
 *        zero.
 */
void storeText(uint8_t* p, const std::string& s, std::size_t size)
{
    const std::size_t n = s.size() < size - 1 ? s.size() : size - 1;
    std::memcpy(p, s.data(), n);
    std::memset(p + n, 0, size - n);
}

/**
 * @brief Read a fixed text field of up to `size` bytes (stops at the first
 *        NUL).
 */
std::string loadText(const uint8_t* p, std::size_t size)
{
    std::size_t n = 0;
    while(n < size && p[n] != 0)
        ++n;
    return std::string(reinterpret_cast<const char*>(p), n);
}

/** @brief Parse a whole string as a number; surrounding blanks allowed. */
bool parseNumber(const std::string& s, double& out)
{
    const char* begin = s.c_str();
    while(*begin == ' ' || *begin == '\t')
        ++begin;
    if(*begin == '\0')
    {
        out = 0.0;   // an empty string converts to 0, as in dbConvert
        return true;
    }
    char* end = 0;
    errno = 0;
    const double v = std::strtod(begin, &end);
    if(end == begin)
        return false;
    while(*end == ' ' || *end == '\t')
        ++end;
    if(*end != '\0')
        return false;
    out = v;
    return true;
}

/** @brief Metadata for the GR/CTRL families of a numeric base type. */
void storeGraphic(uint8_t* out, uint16_t base, bool control, const DbrSource& s)
{
    uint8_t* limits;
    switch(base)
    {
    case DBR_FLOAT:
    case DBR_DOUBLE:
        store16(out + 4, static_cast<uint16_t>(s.precision < 0 ? 0 : s.precision));
        storeText(out + 8, s.units, kMaxUnitsSize);
        limits = out + 16;
        break;
    default:   // SHORT, CHAR, LONG
        storeText(out + 4, s.units, kMaxUnitsSize);
        limits = out + 12;
        break;
    }

    const double values[8] = {
        s.upperDisplay, s.lowerDisplay,
        s.upperAlarm, s.upperWarning, s.lowerWarning, s.lowerAlarm,
        s.upperControl, s.lowerControl
    };
    const unsigned n = control ? 8 : 6;
    const unsigned size = kElement[base];
    for(unsigned i = 0; i < n; ++i)
        storeNumber(limits + i * size, base, values[i]);
}

/**
 * @brief The enum part of a GR or CTRL ENUM reply: the number of states and
 *        their strings (at most 16 of 26 characters).
 */
void storeEnumStrings(uint8_t* out, const DbrSource& s)
{
    const std::size_t n = s.enumStrings.size() < kMaxEnumStates
                        ? s.enumStrings.size() : kMaxEnumStates;
    store16(out + 4, static_cast<uint16_t>(n));
    for(std::size_t i = 0; i < n; ++i)
        storeText(out + 6 + i * kMaxEnumStringSize, s.enumStrings[i], kMaxEnumStringSize);
}

/** @brief Text form of element `i` of `s`, for a DBR_STRING request. */
std::string elementText(const DbrSource& s, std::size_t i)
{
    if(s.nativeType == DBR_STRING)
        return i < s.strings.size() ? s.strings[i] : std::string();
    const double v = i < s.numbers.size() ? s.numbers[i] : 0.0;
    if(s.nativeType == DBR_ENUM && v >= 0 && v < static_cast<double>(s.enumStrings.size())
       && v == std::floor(v))
        return s.enumStrings[static_cast<std::size_t>(v)];
    return formatNumber(v, s.nativeType, s.precision);
}

/**
 * @brief Numeric form of element `i` of `s`.
 *
 * False if a string does not parse.
 */
bool elementNumber(const DbrSource& s, std::size_t i, double& out)
{
    if(s.nativeType == DBR_STRING)
    {
        if(i >= s.strings.size()) { out = 0.0; return true; }
        return parseNumber(s.strings[i], out);
    }
    out = i < s.numbers.size() ? s.numbers[i] : 0.0;
    return true;
}

} // namespace

/**
 * @brief An empty source: a DOUBLE channel with no values, no alarm and time
 *        zero.
 */
DbrSource::DbrSource()
    : nativeType(DBR_DOUBLE), numbers(), strings(),
      status(0), severity(0), secPastEpoch(0), nsec(0),
      units(), precision(-1),
      upperDisplay(0), lowerDisplay(0),
      upperAlarm(0), upperWarning(0), lowerWarning(0), lowerAlarm(0),
      upperControl(0), lowerControl(0),
      enumStrings(), ackt(0), acks(0), className()
{
}

std::size_t DbrSource::elementCount() const
{
    return nativeType == DBR_STRING ? strings.size() : numbers.size();
}

/**
 * @brief The DBR type number tells the family and the value type: 0..6 plain
 *        (STRING, SHORT, FLOAT, ENUM, CHAR, LONG, DOUBLE), +7 STS (with alarm),
 *        +14 TIME (with time stamp), +21 GR (display limits), +28 CTRL (control
 *        limits).
 */
bool dbrReadable(uint16_t type)
{
    return type <= DBR_CTRL_DOUBLE || type == DBR_STSACK_STRING || type == DBR_CLASS_NAME;
}

bool dbrWritable(uint16_t type)
{
    return type <= DBR_DOUBLE || type == DBR_PUT_ACKT || type == DBR_PUT_ACKS;
}

uint16_t dbrBaseType(uint16_t type)
{
    if(type <= DBR_CTRL_DOUBLE)
        return baseOf(type);
    if(type == DBR_PUT_ACKT || type == DBR_PUT_ACKS)
        return DBR_SHORT;
    return DBR_STRING;   // STSACK_STRING, CLASS_NAME
}

uint32_t dbrValueOffset(uint16_t type)
{
    if(type <= DBR_CTRL_DOUBLE)
        return kOffset[familyOf(type)][baseOf(type)];
    if(type == DBR_STSACK_STRING)
        return 8;   // status, severity, ackt, acks
    return 0;
}

/** @brief Bytes of one element of the DBR type's base type. */
uint32_t dbrElementSize(uint16_t type)
{
    return kElement[dbrBaseType(type)];
}

uint32_t dbrPayloadSize(uint16_t type, uint32_t count)
{
    return pad8(dbrValueOffset(type) + count * dbrElementSize(type));
}

/**
 * @brief Encode a reply in the DBR type the client asked for: the metadata
 *        block of its family, then count values converted to the type.
 */
uint32_t encodeDbr(uint16_t type, const DbrSource& src, uint32_t count,
                   uint8_t* out)
{
    if(!dbrReadable(type))
        return ECA_BADTYPE;

    const uint32_t total = dbrPayloadSize(type, count);
    std::memset(out, 0, total);

    const uint16_t base = dbrBaseType(type);

    /* Metadata. */
    if(type == DBR_STSACK_STRING)
    {
        store16(out,     static_cast<uint16_t>(src.status));
        store16(out + 2, static_cast<uint16_t>(src.severity));
        store16(out + 4, src.ackt);
        store16(out + 6, src.acks);
    }
    else if(type == DBR_CLASS_NAME)
    {
        storeText(out, src.className, kMaxStringSize);
        return ECA_NORMAL;
    }
    else
    {
        const Family fam = familyOf(type);
        if(fam != FAM_PLAIN)
        {
            store16(out,     static_cast<uint16_t>(src.status));
            store16(out + 2, static_cast<uint16_t>(src.severity));
        }
        if(fam == FAM_TIME)
        {
            store32(out + 4, src.secPastEpoch);
            store32(out + 8, src.nsec);
        }
        if((fam == FAM_GR || fam == FAM_CTRL) && base != DBR_STRING)
        {
            if(base == DBR_ENUM)
                storeEnumStrings(out, src);
            else
                storeGraphic(out, base, fam == FAM_CTRL, src);
        }
    }

    /* Values. */
    uint8_t* value = out + dbrValueOffset(type);
    const uint32_t size = kElement[base];
    const std::size_t have = src.elementCount();
    for(uint32_t i = 0; i < count && i < have; ++i)
    {
        if(base == DBR_STRING)
        {
            storeText(value + i * size, elementText(src, i), kMaxStringSize);
        }
        else
        {
            double v;
            if(!elementNumber(src, i, v))
                return ECA_NOCONVERT;
            storeNumber(value + i * size, base, v);
        }
    }
    return ECA_NORMAL;
}

/** @brief Decode a DBR payload (the client side), mirroring encodeDbr. */
uint32_t decodeDbr(uint16_t type, uint32_t count, const uint8_t* payload,
                   std::size_t len, DbrSource& out)
{
    out = DbrSource();
    if(!dbrReadable(type))
        return ECA_BADTYPE;
    const uint32_t valueOffset = dbrValueOffset(type);
    if(len < valueOffset)
        return ECA_BADCOUNT;

    if(type == DBR_CLASS_NAME)
    {
        out.nativeType = DBR_STRING;
        out.className = loadText(payload, kMaxStringSize);
        return ECA_NORMAL;
    }
    const uint16_t base = dbrBaseType(type);
    out.nativeType = base;

    /* Metadata, mirroring encodeDbr. */
    if(type == DBR_STSACK_STRING)
    {
        out.status   = static_cast<int16_t>(load16(payload));
        out.severity = static_cast<int16_t>(load16(payload + 2));
        out.ackt     = load16(payload + 4);
        out.acks     = load16(payload + 6);
    }
    else
    {
        const Family fam = familyOf(type);
        if(fam != FAM_PLAIN)
        {
            out.status   = static_cast<int16_t>(load16(payload));
            out.severity = static_cast<int16_t>(load16(payload + 2));
        }
        if(fam == FAM_TIME)
        {
            out.secPastEpoch = load32(payload + 4);
            out.nsec         = load32(payload + 8);
        }
        if((fam == FAM_GR || fam == FAM_CTRL) && base != DBR_STRING)
        {
            if(base == DBR_ENUM)
            {
                const uint16_t n = load16(payload + 4);
                for(uint16_t i = 0; i < n && i < kMaxEnumStates; ++i)
                    out.enumStrings.push_back(loadText(payload + 6 + i * kMaxEnumStringSize,
                                                       kMaxEnumStringSize));
            }
            else
            {
                const uint8_t* limits;
                if(base == DBR_FLOAT || base == DBR_DOUBLE)
                {
                    out.precision = static_cast<int16_t>(load16(payload + 4));
                    out.units = loadText(payload + 8, kMaxUnitsSize);
                    limits = payload + 16;
                }
                else
                {
                    out.units = loadText(payload + 4, kMaxUnitsSize);
                    limits = payload + 12;
                }
                const unsigned size = kElement[base];
                double* const fields[8] = {
                    &out.upperDisplay, &out.lowerDisplay,
                    &out.upperAlarm, &out.upperWarning, &out.lowerWarning, &out.lowerAlarm,
                    &out.upperControl, &out.lowerControl };
                const unsigned n = (fam == FAM_CTRL) ? 8 : 6;
                for(unsigned i = 0; i < n; ++i)
                    *fields[i] = loadNumber(limits + i * size, base);
            }
        }
    }

    /* Values. */
    const uint32_t size = kElement[base];
    const std::size_t room = (len - valueOffset) / size;
    const uint32_t n = count < room ? count : static_cast<uint32_t>(room);
    const uint8_t* value = payload + valueOffset;
    for(uint32_t i = 0; i < n; ++i)
    {
        if(base == DBR_STRING)
            out.strings.push_back(loadText(value + i * size, kMaxStringSize));
        else
            out.numbers.push_back(loadNumber(value + i * size, base));
    }
    return ECA_NORMAL;
}

/**
 * @brief Decode a put's values. libca sends one DBR_STRING as just its text and
 *        NUL padded to 8 bytes, so the last string may be shorter than 40
 *        bytes.
 */
uint32_t decodePut(uint16_t type, uint32_t count,
                   const uint8_t* payload, std::size_t len,
                   const DbrSource& target, DbrPut& out)
{
    out.numbers.clear();
    out.strings.clear();
    out.isString = (target.nativeType == DBR_STRING);

    if(!dbrWritable(type))
        return ECA_BADTYPE;
    if(count == 0)
        return ECA_BADCOUNT;

    const uint16_t base = dbrBaseType(type);
    const uint32_t size = kElement[base];
    /* Strings: libca sends a single DBR_STRING as just its text and NUL,
     * padded to 8 bytes (caput "10" -> 8 bytes), not a full 40-byte element.
     * So the last string element may be shorter than 40 bytes. */
    const uint64_t needed = (base == DBR_STRING)
                          ? static_cast<uint64_t>(count - 1) * size + 1
                          : static_cast<uint64_t>(count) * size;
    if(needed > len)
        return ECA_BADCOUNT;

    for(uint32_t i = 0; i < count; ++i)
    {
        const uint8_t* p = payload + i * size;
        if(base == DBR_STRING)
        {
            const std::size_t avail = len - static_cast<std::size_t>(i) * size;
            const std::size_t limit = avail < kMaxStringSize ? avail : kMaxStringSize;
            const void* nul = std::memchr(p, 0, limit);
            const std::size_t n = nul ? static_cast<const uint8_t*>(nul) - p
                                      : limit;
            const std::string text(reinterpret_cast<const char*>(p), n);

            if(target.nativeType == DBR_STRING)
            {
                out.strings.push_back(text);
                continue;
            }
            if(target.nativeType == DBR_ENUM)
            {
                bool matched = false;
                for(std::size_t k = 0; k < target.enumStrings.size(); ++k)
                {
                    if(target.enumStrings[k] == text)
                    {
                        out.numbers.push_back(static_cast<double>(k));
                        matched = true;
                        break;
                    }
                }
                if(matched)
                    continue;
            }
            double v;
            if(!parseNumber(text, v))
                return ECA_NOCONVERT;
            out.numbers.push_back(v);
        }
        else
        {
            const double v = loadNumber(p, base);
            if(target.nativeType == DBR_STRING)
                out.strings.push_back(formatNumber(v, base, target.precision));
            else
                out.numbers.push_back(v);
        }
    }
    return ECA_NORMAL;
}

/**
 * @brief A number as DBR_STRING text: NaN/Inf spelled out, integer types
 *        without decimals (truncated), doubles with PREC digits (%f below 1e7,
 *        else %e), or %g without a precision.
 */
std::string formatNumber(double value, uint16_t nativeType, int precision)
{
    char buf[64];
    if(std::isnan(value))
        return "NaN";
    if(std::isinf(value))
        return value > 0 ? "Inf" : "-Inf";

    switch(nativeType)
    {
    case DBR_SHORT:
    case DBR_ENUM:
    case DBR_CHAR:
    case DBR_LONG:
        std::snprintf(buf, sizeof buf, "%.0f", std::trunc(value));
        return buf;
    default:
        break;
    }

    if(precision < 0)
    {
        std::snprintf(buf, sizeof buf, "%g", value);
        return buf;
    }
    const int p = precision > 17 ? 17 : precision;
    if(std::fabs(value) < 1e7)
        std::snprintf(buf, sizeof buf, "%.*f", p, value);
    else
        std::snprintf(buf, sizeof buf, "%.*e", p, value);
    return buf;
}

} // namespace ca
} // namespace paras
