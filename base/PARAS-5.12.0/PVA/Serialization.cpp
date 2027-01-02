// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file Serialization.cpp
 * @brief Changed set describing `after` relative to `before`: the bit of every
 *        leaf field (scalar, array, union, variant, structure array) whose
 *        value differs.
 *
 * Implements Serialization.h.
 * @date Aug 7, 2026
 * @author radhika
 */
#include <cstring>
#include <map>
#include "Serialization.h"
#include "PVAWire.h"
#include <utility>
#include "PVALog.h"

namespace
{
/* Reject hostile lengths before vector allocation. */
#ifndef PARAS_PVA_MAX_ARRAY_ELEMENTS
#define PARAS_PVA_MAX_ARRAY_ELEMENTS 65536u
#endif
/**
 * @brief True when `count` elements of at least `minBytesPerElement` bytes can
 *        be in what is left of the message, and the count is within
 *        PARAS_PVA_MAX_ARRAY_ELEMENTS.
 *
 * Checked before resizing, so a bad count cannot make the server allocate
 * memory it does not need.
 */
bool safeArrayCount(const BufferReader& in, uint32_t count, size_t minBytesPerElement)
{
    if(count > static_cast<uint32_t>(PARAS_PVA_MAX_ARRAY_ELEMENTS) || minBytesPerElement == 0)
        return false;
    return static_cast<size_t>(count) <= in.remaining() / minBytesPerElement;
}
}



/**
 * @brief Read one byte.
 *
 * @return false when the data ended
 */
bool Serialization::read(BufferReader& in,uint8_t& value)
{
    value=in.get8();
    return in.good();
}

/**
 * @brief Read a 16-bit value, big-endian.
 *
 * @return false when the data ended
 */
bool Serialization::read(BufferReader& in,uint16_t& v)
{
    v=in.get16();
    return in.good();
}

/**
 * @brief Read a 32-bit value, big-endian.
 *
 * @return false when the data ended
 */
bool Serialization::read(BufferReader& in,uint32_t& v)
{
    v=in.get32();
    return in.good();
}

/**
 * @brief Read a 64-bit value, big-endian.
 *
 * @return false when the data ended
 */
bool Serialization::read(BufferReader& in,uint64_t& v)
{
    v=in.get64();
    return in.good();
}

/**
 * @brief Write one byte.
 *
 * @return false when it did not fit
 */
bool Serialization::write(BufferWriter& out,uint8_t v)
{
    out.put8(v);
    return out.good();
}

/**
 * @brief Write a 16-bit value, big-endian.
 *
 * @return false when it did not fit
 */
bool Serialization::write(BufferWriter& out,uint16_t v)
{
    out.put16(v);
    return out.good();
}

/**
 * @brief Write a 32-bit value, big-endian.
 *
 * @return false when it did not fit
 */
bool Serialization::write(BufferWriter& out,uint32_t v)
{
    out.put32(v);
    return out.good();
}

/**
 * @brief Write a 64-bit value, big-endian.
 *
 * @return false when it did not fit
 */
bool Serialization::write(BufferWriter& out,uint64_t v)
{
    out.put64(v);
    return out.good();
}

/**
 * @brief Read a signed 32-bit value, big-endian.
 *
 * @return false when the data ended
 */
bool Serialization::read(BufferReader& in,
                         int32_t& value)
{
    uint32_t tmp;

    if(!read(in, tmp))
        return false;

    value = static_cast<int32_t>(tmp);

    return true;
}

/**
 * @brief Write a signed 32-bit value, big-endian.
 *
 * @return false when it did not fit
 */
bool Serialization::write(BufferWriter& out,
                          int32_t value)
{
    return write(out,
                 static_cast<uint32_t>(value));
}

/**
 * @brief Copy `len` bytes to `dst`.
 *
 * @return false when the data ended
 */
bool Serialization::readBytes(BufferReader& in,
               void* dst,
               size_t len)
{
    in.getBytes(dst,len);
    return in.good();
}

/**
 * @brief Copy `len` bytes from `src`.
 *
 * @return false when they did not fit
 */
bool Serialization::writeBytes(BufferWriter& out,
                const void* src,
                size_t len)
{
    out.putBytes(src,len);
    return out.good();
}

/** @brief Read a 12-byte server GUID. */
bool Serialization::readGUID(BufferReader& in,
              uint8_t guid[12])
{
    in.getBytes(guid,12);
    return in.good();
}

/** @brief Write a 12-byte server GUID. */
bool Serialization::writeGUID(BufferWriter& out,
               const uint8_t guid[12])
{
    out.putBytes(guid,12);
    return out.good();
}
/**
 * @brief Read an 8-byte message header (magic, version, flags, command, size).
 */
bool Serialization::read(BufferReader& in,
          PVAHeader& h)
{
    read(in,h.magic);
    read(in,h.version);
    read(in,h.flags);
    read(in,h.command);

    Endian endian = getEndian(h.flags);

       if(!read(in, h.payloadSize, endian))
           return false;

    return in.good();
}

/** @brief Write an 8-byte message header (the payload size big-endian). */
bool Serialization::write(BufferWriter& out,
           const PVAHeader& h)
{
    write(out,h.magic);
    write(out,h.version);
    write(out,h.flags);
    write(out,h.command);
    write(out,h.payloadSize);

    return out.good();
}

/** @brief Decode a beacon (PVABeacon::deserialize()). */
bool Serialization::read(BufferReader& in,
          PVABeacon& b)
{
    /* One beacon decoder: see PVABeacon::deserialize(). */
    return b.deserialize(in);
}

/**
 * @brief pvData size encoding: 0-253 in one byte; 254 followed by a 32-bit
 *        size; 255 means null (read as 0).
 *
 * The 32-bit size uses the connection byte order, which PARAS announces as
 * little-endian.
 */
bool Serialization::readSize(BufferReader& in,
                             uint32_t& value)
{
    uint8_t first;
    if(!in.readU8(first))
        return false;

    if(first < 254)
    {
        value = first;
        return true;
    }
    if(first == 255)
    {
        value = 0;
        return true;
    }

    return readLE32(in, value);   // in the reader's byte order
}

/**
 * @brief A pvData size: one byte for 0 to 253, else 254 and 4 bytes
 *        little-endian.
 */
bool Serialization::writeSize(BufferWriter& out,
                              uint32_t value)
{
    if(value < 254)
        return out.writeU8(static_cast<uint8_t>(value));

    if(!out.writeU8(254))
        return false;
    for(int i = 0; i < 4; ++i)
        if(!out.writeU8(static_cast<uint8_t>(value >> (8 * i))))
            return false;
    return true;
}

/**
 * @brief A pvAccess string: a size (Serialization.h) then that many UTF-8
 *        bytes.
 */
bool Serialization::readString(BufferReader& in,
                               std::string& value)
{
    uint32_t len;

    if(!readSize(in,len))
        return false;

    value.resize(len);

    if(len==0)
        return true;

    return in.readBytes((uint8_t*)&value[0],len);
}

/** @brief A pvData string: its size, then the bytes. */
bool Serialization::writeString(BufferWriter& out,
                                const std::string& value)
{
    if(!writeSize(out,value.size()))
        return false;

    if(value.empty())
        return true;

    return out.writeBytes(
            (const uint8_t*)value.data(),
            value.size());
}

/**
 * @brief The same into a fixed char buffer.
 *
 * A string that does not fit is cut (still NUL-terminated), the rest skipped,
 * and false returned so the caller knows it was truncated.
 */
bool Serialization::readString(BufferReader& in,
                                char* dst,
                                size_t maxlen)
{
    uint32_t len;

    if(!readSize(in, len))
        return false;

    /* Empty string */

    if(len == 0)
    {
        if(maxlen > 0)
            dst[0] = '\0';

        return true;
    }

    /* Destination must have room for '\0' */

    if(maxlen == 0)
    {
        in.skip(len);
        return false;
    }

    /* String too long */

    if(len >= maxlen)
    {
        /* Read only what fits */

        if(!in.readBytes((void *)dst, maxlen - 1))
            return false;

        dst[maxlen - 1] = '\0';

        /* Skip remaining bytes */

        in.skip(len - (maxlen - 1));

        /* Indicate truncation */

        return false;
    }

    /* Read complete string */

    if(!in.readBytes(dst, len))
        return false;

    dst[len] = '\0';

    return true;
}

/** @brief A double as 8 bytes of IEEE 754, big-endian. */
bool Serialization::write(BufferWriter& out,
                          double value)
{
    uint64_t bits;

    static_assert(sizeof(double) == sizeof(uint64_t),
                  "double must be 64-bit");

    memcpy(&bits, &value, sizeof(bits));

    return write(out, bits);
}

/**
 * @brief Write a signed 64-bit value, big-endian.
 *
 * @return false when it did not fit
 */
bool Serialization::write(BufferWriter& out,
                          int64_t value)
{
    return write(out,
                 static_cast<uint64_t>(value));
}


/** @brief A 32-bit value, little-endian. */
bool writeLE32(BufferWriter& out, uint32_t v)
{
    out.put8(static_cast<uint8_t>(v & 0xff));
    out.put8(static_cast<uint8_t>((v >> 8) & 0xff));
    out.put8(static_cast<uint8_t>((v >> 16) & 0xff));
    out.put8(static_cast<uint8_t>((v >> 24) & 0xff));

    return out.good();
}


/** @brief A 64-bit value, little-endian. */
bool writeLE64(BufferWriter& out, uint64_t v)
{
    out.put8(static_cast<uint8_t>(v & 0xff));
    out.put8(static_cast<uint8_t>((v >> 8) & 0xff));
    out.put8(static_cast<uint8_t>((v >> 16) & 0xff));
    out.put8(static_cast<uint8_t>((v >> 24) & 0xff));
    out.put8(static_cast<uint8_t>((v >> 32) & 0xff));
    out.put8(static_cast<uint8_t>((v >> 40) & 0xff));
    out.put8(static_cast<uint8_t>((v >> 48) & 0xff));
    out.put8(static_cast<uint8_t>((v >> 56) & 0xff));

    return out.good();
}

/**
 * @brief A 16-bit value in the message's byte order (little-endian unless the
 *        peer said big).
 *
 * @return false when the data ended
 */
bool Serialization::readLE16(
    BufferReader& reader,
    uint16_t& value)
{
    uint8_t b0, b1;
    if(!reader.readU8(b0) || !reader.readU8(b1))
        return false;
    value = reader.byteOrder() == Endian::Big
        ? static_cast<uint16_t>((b0 << 8) | b1)
        : static_cast<uint16_t>(b0 | (b1 << 8));
    return true;
}

/**
 * @brief A little-endian 32-bit value, whatever the connection's byte order.
 */
bool  Serialization::readLE32(BufferReader& in, uint32_t& v)
{
    uint8_t b0, b1, b2, b3;
    PVA_LOG(LogLevel::DEBUG,"\n>>> ENTER Serialization::readLE32 <<<\n");


    if(!in.readU8(b0))
    	 {PVA_LOG(LogLevel::DEBUG,"readLE32 FAILED: b0\n");
        return false;}

    if(!in.readU8(b1))
    {    PVA_LOG(LogLevel::DEBUG,"readLE32 FAILED: b1\n");     return false;}

    if(!in.readU8(b2))
    {   PVA_LOG(LogLevel::DEBUG,"readLE32 FAILED: b2\n");      return false;}

    if(!in.readU8(b3))
    {    PVA_LOG(LogLevel::DEBUG,"readLE32 FAILED: b0\n");     return false;}

    v =
        static_cast<uint32_t>(b0) |
        (static_cast<uint32_t>(b1) << 8) |
        (static_cast<uint32_t>(b2) << 16) |
        (static_cast<uint32_t>(b3) << 24);
    PVA_LOG(LogLevel::DEBUG,"<<< LE32 = 0x%08X >>>\n", v);

    if(in.byteOrder() == Endian::Big)
        v = ((v & 0xFFu) << 24) | ((v & 0xFF00u) << 8) | ((v >> 8) & 0xFF00u) | (v >> 24);

    return true;
}

/** @brief A signed 32-bit value in the message's byte order. */
bool Serialization::readLEInt32(
    BufferReader& in,
    int32_t& v)
{
    uint32_t tmp;

    if(!readLE32(in, tmp))
        return false;

    v = static_cast<int32_t>(tmp);

    return true;
}

/** @brief A signed 32-bit value, little-endian. */
bool Serialization::writeLEInt32(BufferWriter& out,
                                 int32_t value)
{
    return writeLE32(out,
                     static_cast<uint32_t>(value));
}

/** @brief A signed 64-bit value, little-endian. */
bool Serialization::writeLEInt64(BufferWriter& out,
                                 int64_t value)
{
    return writeLE64(out,
                     static_cast<uint64_t>(value));
}

/** @brief A double as 8 bytes of IEEE 754, little-endian. */
bool Serialization::writeLEDouble(BufferWriter& out,
                                  double value)
{
    uint64_t bits;

    memcpy(&bits,
           &value,
           sizeof(bits));

    return writeLE64(out, bits);
}

/** @brief A signed 64-bit value in the given byte order. */
bool Serialization::write(BufferWriter& out,
		int64_t value, Endian endian){
	 if(endian == ::Endian::Little)
	    	writeLEInt64(out,  value);
	    else
	    	write(out,  value);

	    return out.good();

}

/** @brief A signed 32-bit value in the given byte order. */
bool Serialization::write(BufferWriter& out,
        int32_t value, Endian endian){
	 if(endian == ::Endian::Little)
	    	writeLEInt32(out,  value);
	    else
	    	write(out,  value);

	    return out.good();

}

/** @brief A 32-bit value in the given byte order. */
bool Serialization::write(BufferWriter& out,
                          uint32_t value,
                          Endian endian)
{
    if(endian == Endian::Little)
    {
        return writeLE32(out, value);
    }
    else
    {
        return write(out, value);
    }
}

/**
 * @brief NTScalar value fields, little-endian, in the order of
 *        writeNTScalarStructure: value, alarm, timeStamp, display, control,
 *        valueAlarm.
 */
bool Serialization::writeNTScalar(
        BufferWriter& out,
        const NTScalar& v)
{
    if(!writeLEDouble(out, v.value))
        return false;

    if(!writeLE32(out,
                  static_cast<uint32_t>(v.alarmSeverity)))
        return false;

    if(!writeLE32(out,
                  static_cast<uint32_t>(v.alarmStatus)))
        return false;

    if(!writeString(out, v.alarmMessage))
        return false;

    if(!writeLE64(out,
                  static_cast<uint64_t>(
                      v.secondsPastEpoch)))
        return false;

    if(!writeLE32(out,
                  static_cast<uint32_t>(
                      v.nanoseconds)))
        return false;

    if(!writeLE32(out,
                  static_cast<uint32_t>(
                      v.userTag)))
        return false;
    /*
        * display
        */
       if(!writeLEDouble(out, v.displayLimitLow))
           return false;

       if(!writeLEDouble(out, v.displayLimitHigh))
           return false;

       if(!writeString(out, v.displayDescription))
           return false;

       if(!writeString(out, v.displayUnits))
           return false;

       if(!writeLEInt32(out, v.displayPrecision))
           return false;

       /*
        * display.form
        */
       if(!writeLEInt32(out, v.formIndex))
           return false;

       if(!writeSize(out,
                     static_cast<uint32_t>(
                         v.formChoices.size())))
           return false;

       for(const std::string& choice :
           v.formChoices)
       {
           if(!writeString(out, choice))
               return false;
       }

       /*
        * control
        */
       if(!writeLEDouble(out, v.controlLimitLow))
           return false;

       if(!writeLEDouble(out, v.controlLimitHigh))
           return false;

       if(!writeLEDouble(out, v.controlMinStep))
           return false;

       /*
        * valueAlarm
        */
       uint8_t active =
           v.valueAlarmActive ? 1 : 0;


       if(!writeLEDouble(out, v.lowAlarmLimit))
           return false;

       if(!writeLEDouble(out, v.lowWarningLimit))
           return false;

       if(!writeLEDouble(out, v.highWarningLimit))
           return false;

       if(!writeLEDouble(out, v.highAlarmLimit))
           return false;

       if(!writeLEInt32(out, v.lowAlarmSeverity))
           return false;

       if(!writeLEInt32(out, v.lowWarningSeverity))
           return false;

       if(!writeLEInt32(out, v.highWarningSeverity))
           return false;

       if(!writeLEInt32(out, v.highAlarmSeverity))
           return false;

       if(!writeLEDouble(out, v.hysteresis))
           return false;

       PVA_LOG(LogLevel::DEBUG,"NTScalar serialized:\n");
       PVA_LOG(LogLevel::DEBUG,"  lowAlarmSeverity     = %d\n", v.lowAlarmSeverity);
       PVA_LOG(LogLevel::DEBUG,"  lowWarningSeverity   = %d\n", v.lowWarningSeverity);
       PVA_LOG(LogLevel::DEBUG,"  highWarningSeverity  = %d\n", v.highWarningSeverity);
       PVA_LOG(LogLevel::DEBUG,"  highAlarmSeverity    = %d\n", v.highAlarmSeverity);
       PVA_LOG(LogLevel::DEBUG,"  hysteresis           = %g\n", v.hysteresis);
       PVA_LOG(LogLevel::DEBUG,"  total bytes          = %zu\n", out.position());

       return out.good();



    return out.good();
}

/** @brief The same, big-endian (for a client that chose big-endian). */
bool Serialization::writeNTScalarBE(
        BufferWriter& out,
        const NTScalar& v)
{
    /*
     * value
     */
    if(!write(out, v.value))
        return false;

    /*
     * alarm
     */
    if(!write(out, v.alarmSeverity))
        return false;

    if(!write(out, v.alarmStatus))
        return false;

    if(!writeString(out, v.alarmMessage))
        return false;

    /*
     * timeStamp
     */
    if(!write(out, v.secondsPastEpoch))
        return false;

    if(!write(out, v.nanoseconds))
        return false;

    if(!write(out, v.userTag))
        return false;

    /*
     * display
     */
    if(!write(out, v.displayLimitLow))
        return false;

    if(!write(out, v.displayLimitHigh))
        return false;

    if(!writeString(out, v.displayDescription))
        return false;

    if(!writeString(out, v.displayUnits))
        return false;

    if(!write(out, v.displayPrecision))
        return false;

    /*
     * display.form
     */
    if(!write(out, v.formIndex))
        return false;

    if(!writeSize(out,
                  static_cast<uint32_t>(
                      v.formChoices.size())))
        return false;

    for(const std::string& choice :
        v.formChoices)
    {
        if(!writeString(out, choice))
            return false;
    }

    /*
     * control
     */
    if(!write(out, v.controlLimitLow))
        return false;

    if(!write(out, v.controlLimitHigh))
        return false;

    if(!write(out, v.controlMinStep))
        return false;

    /*
     * valueAlarm
     */
    uint8_t active =
        v.valueAlarmActive ? 1 : 0;

    if(!write(out, active))
        return false;

    if(!write(out, v.lowAlarmLimit))
        return false;

    if(!write(out, v.lowWarningLimit))
        return false;

    if(!write(out, v.highWarningLimit))
        return false;

    if(!write(out, v.highAlarmLimit))
        return false;

    if(!write(out, v.lowAlarmSeverity))
        return false;

    if(!write(out, v.lowWarningSeverity))
        return false;

    if(!write(out, v.highWarningSeverity))
        return false;

    if(!write(out, v.highAlarmSeverity))
        return false;

    if(!write(out, v.hysteresis))
        return false;

    return out.good();
}

/**
 * @brief The NTScalar type description (introspection), field by field as pvget
 *        -v shows it: the id "epics:nt/NTScalar:1.0" and each member's type
 *        code and name.
 */
bool Serialization::writeNTScalarStructure(BufferWriter& out)
{
    /*
     * ---------------------------------------------------------
     * NTScalar introspection structure
     *
     * Equivalent to:
     *
     * epics:nt/NTScalar:1.0
     *
     * This function writes ONLY the structure description.
     *
     * It does NOT write:
     *
     *   request ID
     *   GET subtype
     *   status
     *   changed bitset
     *   actual PV value
     *
     * Those belong to the GET response layer.
     * ---------------------------------------------------------
     */

    /*
     * Root structure
     *
     * 80
     * 15 "epics:nt/NTScalar:1.0"
     */
    out.put8(0x80);

    if(!writeString(out,
                    "epics:nt/NTScalar:1.0"))
        return false;


    /*
     * ---------------------------------------------------------
     * value : double
     *
     * 06 05 "value" 43
     * ---------------------------------------------------------
     */
    out.put8(0x06);

    if(!writeString(out, "value"))
        return false;

    out.put8(0x43);


    /*
     * ---------------------------------------------------------
     * alarm : structure
     *
     * 05 "alarm"
     * 80
     * 07 "alarm_t"
     * ---------------------------------------------------------
     */
    if(!writeString(out, "alarm"))
        return false;

    out.put8(0x80);

    if(!writeString(out, "alarm_t"))
        return false;


    /*
     * alarm.severity : int32
     */
    out.put8(0x03);

    if(!writeString(out, "severity"))
        return false;

    out.put8(0x22);


    /*
     * alarm.status : int32
     */
    if(!writeString(out, "status"))
        return false;

    out.put8(0x22);


    /*
     * alarm.message : string
     */
    if(!writeString(out, "message"))
        return false;

    out.put8(0x60);


    /*
     * ---------------------------------------------------------
     * timeStamp : structure
     * ---------------------------------------------------------
     */
    if(!writeString(out, "timeStamp"))
        return false;

    out.put8(0x80);

    if(!writeString(out, "time_t"))
        return false;


    /*
     * timeStamp.secondsPastEpoch : int64
     */
    out.put8(0x03);

    if(!writeString(out, "secondsPastEpoch"))
        return false;

    out.put8(0x23);


    /*
     * timeStamp.nanoseconds : int32
     */
    if(!writeString(out, "nanoseconds"))
        return false;

    out.put8(0x22);


    /*
     * timeStamp.userTag : int32
     */
    if(!writeString(out, "userTag"))
        return false;

    out.put8(0x22);


    /*
     * ---------------------------------------------------------
     * display : structure
     * ---------------------------------------------------------
     */
    if(!writeString(out, "display"))
        return false;

    out.put8(0x80);

    /*
     * Structure ID / type marker
     */
    out.put8(0x00);


    /*
     * display.limitLow : double
     */
    out.put8(0x06);

    if(!writeString(out, "limitLow"))
        return false;

    out.put8(0x43);


    /*
     * display.limitHigh : double
     */
    if(!writeString(out, "limitHigh"))
        return false;

    out.put8(0x43);


    /*
     * display.description : string
     */
    if(!writeString(out, "description"))
        return false;

    out.put8(0x60);


    /*
     * display.units : string
     */
    if(!writeString(out, "units"))
        return false;

    out.put8(0x60);


    /*
     * display.precision : int32
     */
    if(!writeString(out, "precision"))
        return false;

    out.put8(0x22);


    /*
     * display.form : structure
     */
    if(!writeString(out, "form"))
        return false;

    out.put8(0x80);

    if(!writeString(out, "enum_t"))
        return false;


    /*
     * display.form.index : int32
     */
    out.put8(0x02);

    if(!writeString(out, "index"))
        return false;

    out.put8(0x22);


    /*
     * display.form.choices : string[]
     */
    if(!writeString(out, "choices"))
        return false;

    out.put8(0x68);


    /*
     * ---------------------------------------------------------
     * control : structure
     * ---------------------------------------------------------
     */
    if(!writeString(out, "control"))
        return false;

    out.put8(0x80);

    /*
     * Structure ID / type marker
     */
    out.put8(0x00);


    /*
     * control.limitLow : double
     */
    out.put8(0x03);

    if(!writeString(out, "limitLow"))
        return false;

    out.put8(0x43);


    /*
     * control.limitHigh : double
     */
    if(!writeString(out, "limitHigh"))
        return false;

    out.put8(0x43);


    /*
     * control.minStep : double
     */
    if(!writeString(out, "minStep"))
        return false;

    out.put8(0x43);


    /*
     * ---------------------------------------------------------
     * valueAlarm : structure
     * ---------------------------------------------------------
     */
    if(!writeString(out, "valueAlarm"))
        return false;

    out.put8(0x80);

    out.put8(0x00);


    /*
     * valueAlarm.active : boolean
     *
     * This field exists in the GET INIT structure.
     *
     * It is NOT the same thing as the value-response
     * changed-bitset.
     */
    out.put8(0x0A);

    if(!writeString(out, "active"))
        return false;

    out.put8(0x00);


    /*
     * lowAlarmLimit : double
     */
    if(!writeString(out, "lowAlarmLimit"))
        return false;

    out.put8(0x43);


    /*
     * lowWarningLimit : double
     */
    if(!writeString(out, "lowWarningLimit"))
        return false;

    out.put8(0x43);


    /*
     * highWarningLimit : double
     */
    if(!writeString(out, "highWarningLimit"))
        return false;

    out.put8(0x43);


    /*
     * highAlarmLimit : double
     */
    if(!writeString(out, "highAlarmLimit"))
        return false;

    out.put8(0x43);


    /*
     * lowAlarmSeverity : int32
     */
    if(!writeString(out, "lowAlarmSeverity"))
        return false;

    out.put8(0x22);


    /*
     * lowWarningSeverity : int32
     */
    if(!writeString(out, "lowWarningSeverity"))
        return false;

    out.put8(0x22);


    /*
     * highWarningSeverity : int32
     */
    if(!writeString(out, "highWarningSeverity"))
        return false;

    out.put8(0x22);


    /*
     * highAlarmSeverity : int32
     */
    if(!writeString(out, "highAlarmSeverity"))
        return false;

    out.put8(0x22);


    /*
     * hysteresis : double
     */
    if(!writeString(out, "hysteresis"))
        return false;

    out.put8(0x43);


    return out.good();
}

/** @brief Only the fields whose bit is set in changed (a monitor update). */
bool Serialization::writeNTScalar(
    BufferWriter& out,
    const NTScalar& v,
    const BitSet& changed)
{
    /*
     * ------------------------------------------------
     * NTScalar field numbering
     *
     *  0  root
     *  1  value
     *  2  alarm
     *  3  alarm.severity
     *  4  alarm.status
     *  5  alarm.message
     *  6  timeStamp
     *  7  timeStamp.secondsPastEpoch
     *  8  timeStamp.nanoseconds
     *  9  timeStamp.userTag
     * 10  display
     * 11  display.limitLow
     * 12  display.limitHigh
     * 13  display.description
     * 14  display.units
     * 15  display.precision
     * 16  display.form
     * 17  display.form.index
     * 18  display.form.choices
     * 19  control
     * 20  control.limitLow
     * 21  control.limitHigh
     * 22  control.minStep
     * 23  valueAlarm
     * 24  valueAlarm.active
     * 25  valueAlarm.lowAlarmLimit
     * 26  valueAlarm.lowWarningLimit
     * 27  valueAlarm.highWarningLimit
     * 28  valueAlarm.highAlarmLimit
     * 29  valueAlarm.lowAlarmSeverity
     * 30  valueAlarm.lowWarningSeverity
     * 31  valueAlarm.highWarningSeverity
     * 32  valueAlarm.highAlarmSeverity
     * 33  valueAlarm.hysteresis
     * ------------------------------------------------
     */

    /* value */
    if(changed.test(1))
    {
        if(!writeLEDouble(out, v.value))
            return false;
    }

    /* alarm.severity */
    if(changed.test(3))
    {
        if(!writeLEInt32(out, v.alarmSeverity))
            return false;
    }

    /* alarm.status */
    if(changed.test(4))
    {
        if(!writeLEInt32(out, v.alarmStatus))
            return false;
    }

    /* alarm.message */
    if(changed.test(5))
    {
        if(!writeString(out, v.alarmMessage))
            return false;
    }

    /* timeStamp.secondsPastEpoch */
    if(changed.test(7))
    {
        if(!writeLEInt64(out,
                         v.secondsPastEpoch))
            return false;
    }

    /* timeStamp.nanoseconds */
    if(changed.test(8))
    {
        if(!writeLEInt32(out,
                         v.nanoseconds))
            return false;
    }

    /* timeStamp.userTag */
    if(changed.test(9))
    {
        if(!writeLEInt32(out,
                         v.userTag))
            return false;
    }

    /* display.limitLow */
    if(changed.test(11))
    {
        if(!writeLEDouble(out,
                          v.displayLimitLow))
            return false;
    }

    /* display.limitHigh */
    if(changed.test(12))
    {
        if(!writeLEDouble(out,
                          v.displayLimitHigh))
            return false;
    }

    /* display.description */
    if(changed.test(13))
    {
        if(!writeString(out,
                        v.displayDescription))
            return false;
    }

    /* display.units */
    if(changed.test(14))
    {
        if(!writeString(out,
                        v.displayUnits))
            return false;
    }

    /* display.precision */
    if(changed.test(15))
    {
        if(!writeLEInt32(out,
                         v.displayPrecision))
            return false;
    }

    /* display.form.index */
    if(changed.test(17))
    {
        if(!writeLEInt32(out,
                         v.formIndex))
            return false;
    }

    /* display.form.choices */
    if(changed.test(18))
    {
        if(!writeSize(
                out,
                static_cast<uint32_t>(
                    v.formChoices.size())))
        {
            return false;
        }

        for(const std::string& choice :
            v.formChoices)
        {
            if(!writeString(out, choice))
                return false;
        }
    }

    /* control.limitLow */
    if(changed.test(20))
    {
        if(!writeLEDouble(out,
                          v.controlLimitLow))
            return false;
    }

    /* control.limitHigh */
    if(changed.test(21))
    {
        if(!writeLEDouble(out,
                          v.controlLimitHigh))
            return false;
    }

    /* control.minStep */
    if(changed.test(22))
    {
        if(!writeLEDouble(out,
                          v.controlMinStep))
            return false;
    }

    /* valueAlarm.active */
    if(changed.test(24))
    {
        uint8_t active =
            v.valueAlarmActive ? 1 : 0;

        if(!out.writeU8(active))
            return false;
    }

    /* valueAlarm.lowAlarmLimit */
    if(changed.test(25))
    {
        if(!writeLEDouble(out,
                          v.lowAlarmLimit))
            return false;
    }

    /* valueAlarm.lowWarningLimit */
    if(changed.test(26))
    {
        if(!writeLEDouble(out,
                          v.lowWarningLimit))
            return false;
    }

    /* valueAlarm.highWarningLimit */
    if(changed.test(27))
    {
        if(!writeLEDouble(out,
                          v.highWarningLimit))
            return false;
    }

    /* valueAlarm.highAlarmLimit */
    if(changed.test(28))
    {
        if(!writeLEDouble(out,
                          v.highAlarmLimit))
            return false;
    }

    /* valueAlarm.lowAlarmSeverity */
    if(changed.test(29))
    {
        if(!writeLEInt32(out,
                         v.lowAlarmSeverity))
            return false;
    }

    /* valueAlarm.lowWarningSeverity */
    if(changed.test(30))
    {
        if(!writeLEInt32(out,
                         v.lowWarningSeverity))
            return false;
    }

    /* valueAlarm.highWarningSeverity */
    if(changed.test(31))
    {
        if(!writeLEInt32(out,
                         v.highWarningSeverity))
            return false;
    }

    /* valueAlarm.highAlarmSeverity */
    if(changed.test(32))
    {
        if(!writeLEInt32(out,
                         v.highAlarmSeverity))
            return false;
    }

    /* valueAlarm.hysteresis */
    if(changed.test(33))
    {
        if(!writeLEDouble(out,
                          v.hysteresis))
            return false;
    }

    return out.good();
}




/** @brief A 16-bit value in the given byte order. */
bool Serialization::read(BufferReader& in,
                           uint16_t& value,
                           Endian endian)
{
    if(endian == ::Endian::Little)
    	readLE16(in,  value);
    else
    	read(in,  value);

    return in.good();
}

/** @brief A 32-bit value in the given byte order. */
bool Serialization::read(BufferReader& in,
                           uint32_t& value,
                           Endian endian)
{
    if(endian == Endian::Little)
        readLE32(in,  value);
    else
    	read(in,  value);

    return in.good();
}

/** @brief A 64-bit integer in the given byte order. */
bool Serialization::read(BufferReader& in,
                           uint64_t& value,
                           Endian endian)
{
    if(endian == Endian::Little)
    {
    	uint32_t lo,hi;
          readLE32(in,  lo);
          readLE32(in,  hi);

        value = static_cast<uint64_t>(lo) |
                (static_cast<uint64_t>(hi) << 32);
    }
    else
    {
        read(in,value);
    }

    return in.good();
}

/**
 * @brief The byte order of a message, from its header flags: bit 7 set means
 *        big-endian.
 */
Endian
Serialization::getEndian(uint8_t flags)
{
    PVA_LOG(LogLevel::DEBUG,
        "Updated endian: flags=0x%02X -> %s",
        flags,
        (flags & 0x80) ? "BIG" : "LITTLE");

    if(flags & 0x80)
        return Endian::Big;

    return Endian::Little;
}
/** @brief A BitSet from raw bytes: the byte count (a size) then the bytes. */
bool Serialization::writeBitSet(
    BufferWriter& out,
    const uint8_t* data,
    size_t size)
{
    if(data == nullptr)
        return false;

    if(size == 0)
        return false;

    for(size_t i = 0; i < size; ++i)
    {
        out.put8(data[i]);

    }

    return out.good();
}

/**
 * @brief A BitSet as pvAccess sends it: the byte count, then whole 64-bit words
 *        little-endian and the last partial word byte by byte, trailing zero
 *        bytes the byte count covering only the bytes actually sent.
 */
bool Serialization::writeBitSet(
    BufferWriter& out,
    const BitSet& bitset)
{
    size_t bytes = bitset.byteSize();

    /*
     * Empty BitSet
     *
     * PVA encoding:
     *
     * 00
     */
    if(bytes == 0)
    {
        return writeSize(out, 0);
    }

    if(bytes > UINT32_MAX)
            return false;
    /*
     * Number of significant bytes.
     */
    if(!writeSize(
            out,
            static_cast<uint32_t>(bytes)))
    {
        return false;
    }

    /*
     * BitSet bytes are serialized from
     * lowest byte to highest byte.
     *
     * Bit 0 -> bit 0 of byte 0
     * Bit 7 -> bit 7 of byte 0
     * Bit 8 -> bit 0 of byte 1
     */
    for(size_t i = 0; i < bytes; ++i)
    {
        if(!out.writeU8(bitset.byte(i)))
            return false;
    }

    return out.good();
}



/**
 * @brief The type description of one field, recursively: its type code, and for
 *        a structure or union its id and each member's name and description,
 *        for an array of them the element description.
 *
 * This is the introspection the client uses to read the values that follow.
 */
bool Serialization::writeFieldDesc(
    BufferWriter& out,
    const TypeDef::Field* field)
{
    if(!field)
        return false;

    switch(field->type)
    {
        case PVATypeCode::Union: case PVATypeCode::Variant:
        case PVATypeCode::BoolArray: case PVATypeCode::Int8Array: case PVATypeCode::UInt8Array:
        case PVATypeCode::Int16Array: case PVATypeCode::UInt16Array: case PVATypeCode::Int32Array:
        case PVATypeCode::UInt32Array: case PVATypeCode::Int64Array: case PVATypeCode::UInt64Array:
        case PVATypeCode::Float32Array:
            return pvawire::writeFieldDesc(out, *field);

        case PVATypeCode::Struct:
        {
            /*
             * PVA Structure
             */
            out.put8(0x80);

            /*
             * Structure ID
             */
            if(!Serialization::writeString(
                    out,
                    field->id))
            {
                return false;
            }

            /*
             * Number of members
             */
            const uint32_t count =
                static_cast<uint32_t>(
                    field->children.size());

            if(!Serialization::writeSize(
                    out,
                    count))
            {
                return false;
            }

            /*
             * Members
             */
            for(const auto& child : field->children)
            {
                if(!child)
                    return false;

                /*
                 * Member name
                 */
                if(!Serialization::writeString(
                        out,
                        child->name))
                {
                    return false;
                }

                /*
                 * Member type
                 */
                if(!Serialization::writeFieldDesc(
                        out,
                        child.get()))
                {
                    return false;
                }
            }

            return true;
        }

        case PVATypeCode::StructureArray:
        {
            /*
             * PVA Structure Array
             *
             * StructureArray FieldDesc:
             *
             *     0x88 + Structure FieldDesc
             *
             * The embedded Structure FieldDesc describes
             * ONE element of the array.
             */

            out.put8(0x88);

            /*
             * Embedded structure descriptor.
             *
             * This is equivalent to a normal Structure:
             *
             *     0x80
             *     structure ID
             *     member count
             *     members...
             */

            out.put8(0x80);

            /*
             * Structure ID of array element.
             */
            if(!Serialization::writeString(
                    out,
                    field->id))
            {
                return false;
            }

            /*
             * Number of members in one array element.
             */
            const uint32_t count =
                static_cast<uint32_t>(
                    field->children.size());

            if(!Serialization::writeSize(
                    out,
                    count))
            {
                return false;
            }

            /*
             * Members of the array element structure.
             */
            for(const auto& child : field->children)
            {
                if(!child)
                    return false;

                /*
                 * Member name.
                 */
                if(!Serialization::writeString(
                        out,
                        child->name))
                {
                    return false;
                }

                /*
                 * Member type descriptor.
                 */
                if(!Serialization::writeFieldDesc(
                        out,
                        child.get()))
                {
                    return false;
                }
            }

            return true;
        }

        case PVATypeCode::Bool:
            out.put8(0x00);
            return true;

        case PVATypeCode::Int32:
            out.put8(0x22);
            return true;

        case PVATypeCode::Int64:
            out.put8(0x23);
            return true;

        case PVATypeCode::Float64:
            out.put8(0x43);
            return true;

        case PVATypeCode::String:
            out.put8(0x60);
            return true;

        case PVATypeCode::StringArray:
            out.put8(0x68);
            return true;

        case PVATypeCode::DoubleArray:
            out.put8(0x4B);
            return true;

        default:
            return false;
    }
}
/** @brief Mark every field (structure and leaves) as changed. */
static void buildChangedBitSetRecursive(
    const TypeDef::Field* field,
    BitSet& changed)
{
    if(field == nullptr)
        return;

    /*
     * Normal structure:
     *
     * The structure itself has no value bytes.
     * Walk its children.
     */
    if(field->type == PVATypeCode::Struct)
    {
        for(const auto& child : field->children)
        {
            if(child)
            {
                buildChangedBitSetRecursive(
                    child.get(),
                    changed);
            }
        }

        return;
    }

    /*
     * Structure array:
     *
     * The array itself is the serialized value.
     *
     * Do NOT walk the element members here.
     * The array field offset identifies the
     * complete structure-array value.
     */
    if(field->type == PVATypeCode::StructureArray)
    {
        changed.set(field->offset);
        return;
    }

    /*
     * Primitive / primitive array.
     */
    changed.set(field->offset);
}

namespace
{
/**
 * @brief Whether two doubles have the same bits (so NaN equals NaN, and -0.0
 *        differs from 0.0): a change the client could see on the wire is never
 *        missed.
 */
bool sameBits(double a, double b)
{
    /* Bitwise: NaN equals NaN, and -0.0 differs from 0.0, so a change the
     * client could see on the wire is never hidden. */
    return std::memcmp(&a, &b, sizeof a) == 0;
}

bool sameNode(const PVValue::Node& a, const PVValue::Node& b);

/**
 * @brief Whether two structures' members have the same names and the same
 *        values (sameNode() on each).
 */
bool sameChildren(const std::map<std::string, PVValue::Node>& a,
                  const std::map<std::string, PVValue::Node>& b)
{
    if(a.size() != b.size())
        return false;
    for(std::map<std::string, PVValue::Node>::const_iterator ia = a.begin(), ib = b.begin();
        ia != a.end(); ++ia, ++ib)
    {
        if(ia->first != ib->first || !sameNode(ia->second, ib->second))
            return false;
    }
    return true;
}

/** @brief Whether two value nodes hold the same value (kind and contents). */
bool sameNode(const PVValue::Node& a, const PVValue::Node& b)
{
    if(a.kind != b.kind)
        return false;

    switch(a.kind)
    {
        case PVValue::Kind::None:    return true;
        case PVValue::Kind::Bool:    return a.boolValue == b.boolValue;
        case PVValue::Kind::Int32:   return a.int32Value == b.int32Value;
        case PVValue::Kind::Int64:   return a.int64Value == b.int64Value;
        case PVValue::Kind::Float64: return sameBits(a.float64Value, b.float64Value);
        case PVValue::Kind::String:  return a.stringValue == b.stringValue;
        case PVValue::Kind::StringArray:
            return a.stringArrayValue == b.stringArrayValue;
        case PVValue::Kind::DoubleArray:
            return a.doubleArrayValue.size() == b.doubleArrayValue.size() &&
                   (a.doubleArrayValue.empty() ||
                    std::memcmp(a.doubleArrayValue.data(), b.doubleArrayValue.data(),
                                a.doubleArrayValue.size() * sizeof(double)) == 0);
        case PVValue::Kind::RawArray:
            return a.elementCode == b.elementCode && a.rawBytes == b.rawBytes;
        case PVValue::Kind::Structure:
            return sameChildren(a.children, b.children);
        case PVValue::Kind::StructureArray:
            if(a.structureArrayValue.size() != b.structureArrayValue.size())
                return false;
            for(std::size_t i = 0; i < a.structureArrayValue.size(); ++i)
                if(!sameNode(a.structureArrayValue[i], b.structureArrayValue[i]))
                    return false;
            return true;
        case PVValue::Kind::Union:
            return a.unionSelector == b.unionSelector && sameChildren(a.children, b.children);
        case PVValue::Kind::Variant:
            return sameChildren(a.children, b.children);
    }
    return false;
}

/** @brief The child `name` of `parent`, or null. */
const PVValue::Node* childNode(const PVValue::Node* parent, const std::string& name)
{
    if(parent == nullptr)
        return nullptr;
    std::map<std::string, PVValue::Node>::const_iterator it = parent->children.find(name);
    return it == parent->children.end() ? nullptr : &it->second;
}

/** @brief Mark each leaf that differs between before and after. */
void buildDiffBitSetRecursive(const TypeDef::Field* field,
                              const PVValue::Node* before,
                              const PVValue::Node* after,
                              BitSet& changed)
{
    if(field == nullptr)
        return;

    if(field->type == PVATypeCode::Struct)
    {
        for(const auto& child : field->children)
        {
            if(child)
                buildDiffBitSetRecursive(child.get(),
                                         childNode(before, child->name),
                                         childNode(after, child->name),
                                         changed);
        }
        return;
    }

    /* Leaf, as in buildChangedBitSet(): scalars, arrays, unions, variants
     * and structure arrays are each one changed bit. */
    const bool differs = (before == nullptr || after == nullptr)
                         ? before != after
                         : !sameNode(*before, *after);
    if(differs)
        changed.set(field->offset);
}
} // namespace

/**
 * @brief The changed-bits between two values of one type: what a monitor update
 *        needs to send.
 */
bool Serialization::buildDiffBitSet(
    const TypeDef& type,
    const PVValue& before,
    const PVValue& after,
    BitSet& changed)
{
    const TypeDef::Field* root = type.root();
    if(root == nullptr)
        return false;

    for(const auto& child : root->children)
    {
        if(child)
            buildDiffBitSetRecursive(child.get(),
                                     childNode(&before.root, child->name),
                                     childNode(&after.root, child->name),
                                     changed);
    }
    return true;
}

/**
 * @brief The changed-bits with every field set: a complete value (GET, the
 *        first monitor event).
 */
bool Serialization::buildChangedBitSet(
    const TypeDef& type,
    BitSet& changed)
{
    changed.clear();

    const TypeDef::Field* root = type.root();

    if(root == nullptr)
        return false;

    for(const auto& child : root->children)
    {
        if(child)
        {
            buildChangedBitSetRecursive(
                child.get(),
                changed);
        }
    }

    return true;
}
/**
 * @brief Values of the fields set in changed, in field-offset order (the order
 *        the client expects).
 */
bool Serialization::writePVValue(
    BufferWriter& out,
    const TypeDef& type,
    const NTScalar& value,
    const BitSet& changed)
{
    const TypeDef::Field* root = type.root();

    if(root == nullptr)
        return false;

    /*
     * The root itself is not serialized as value data.
     *
     * Traverse its children in TypeDef order.
     */
    for(const auto& child : root->children)
    {
        if(child == nullptr)
            continue;

        if(!writePVField(
                out,
                child.get(),
                value,
                changed,
                ""))
            return false;
    }

    return out.good();
}

/**
 * @brief One NTScalar field (and, for a structure, its members) if set in
 *        changed.
 */
bool Serialization::writePVField(
    BufferWriter& out,
    const TypeDef::Field* field,
    const NTScalar& value,
    const BitSet& changed,
    const std::string& path)
{
    if(field == nullptr)
        return false;

    /*
     * Build complete field path.
     *
     * Examples:
     *
     * value
     * alarm.severity
     * display.limitLow
     * display.form.index
     * valueAlarm.hysteresis
     */
    std::string currentPath;

    if(path.empty())
        currentPath = field->name;
    else
        currentPath = path + "." + field->name;

    /*
     * Structure:
     *
     * Don't write anything for the structure itself.
     * Recursively serialize its children.
     */
    if(field->type == PVATypeCode::Struct)
    {
        for(const auto& child : field->children)
        {
            if(child == nullptr)
                continue;

            if(!writePVField(
                    out,
                    child.get(),
                    value,
                    changed,
                    currentPath))
                return false;
        }

        return true;
    }

    /*
     * Leaf field.
     *
     * TypeDef::Field::offset is the BitSet index.
     */
    if(!changed.test(field->offset))
        return true;

    return writeNTScalarField(
        out,
        field,
        value,
        currentPath);
}

/**
 * @brief The value of one NTScalar field, found by its path ("alarm.severity"
 *        ...).
 */
bool Serialization::writeNTScalarField(
    BufferWriter& out,
    const TypeDef::Field* field,
    const NTScalar& v,
    const std::string& path)
{
    if(field == nullptr)
        return false;

    switch(field->type)
    {
        case PVATypeCode::Float64:

            if(path == "value")
                return writeLEDouble(
                    out,
                    v.value);

            if(path == "display.limitLow")
                return writeLEDouble(
                    out,
                    v.displayLimitLow);

            if(path == "display.limitHigh")
                return writeLEDouble(
                    out,
                    v.displayLimitHigh);

            if(path == "control.limitLow")
                return writeLEDouble(
                    out,
                    v.controlLimitLow);

            if(path == "control.limitHigh")
                return writeLEDouble(
                    out,
                    v.controlLimitHigh);

            if(path == "control.minStep")
                return writeLEDouble(
                    out,
                    v.controlMinStep);

            if(path == "valueAlarm.lowAlarmLimit")
                return writeLEDouble(
                    out,
                    v.lowAlarmLimit);

            if(path == "valueAlarm.lowWarningLimit")
                return writeLEDouble(
                    out,
                    v.lowWarningLimit);

            if(path == "valueAlarm.highWarningLimit")
                return writeLEDouble(
                    out,
                    v.highWarningLimit);

            if(path == "valueAlarm.highAlarmLimit")
                return writeLEDouble(
                    out,
                    v.highAlarmLimit);

            if(path == "valueAlarm.hysteresis")
                return writeLEDouble(
                    out,
                    v.hysteresis);

            break;


        case PVATypeCode::Int32:

            if(path == "alarm.severity")
                return writeLEInt32(
                    out,
                    v.alarmSeverity);

            if(path == "alarm.status")
                return writeLEInt32(
                    out,
                    v.alarmStatus);

            if(path == "timeStamp.nanoseconds")
                return writeLEInt32(
                    out,
                    v.nanoseconds);

            if(path == "timeStamp.userTag")
                return writeLEInt32(
                    out,
                    v.userTag);

            if(path == "display.precision")
                return writeLEInt32(
                    out,
                    v.displayPrecision);

            if(path == "display.form.index")
                return writeLEInt32(
                    out,
                    v.formIndex);

            if(path == "valueAlarm.lowAlarmSeverity")
                return writeLEInt32(
                    out,
                    v.lowAlarmSeverity);

            if(path == "valueAlarm.lowWarningSeverity")
                return writeLEInt32(
                    out,
                    v.lowWarningSeverity);

            if(path == "valueAlarm.highWarningSeverity")
                return writeLEInt32(
                    out,
                    v.highWarningSeverity);

            if(path == "valueAlarm.highAlarmSeverity")
                return writeLEInt32(
                    out,
                    v.highAlarmSeverity);

            break;


        case PVATypeCode::Int64:

            if(path == "timeStamp.secondsPastEpoch")
                return writeLEInt64(
                    out,
                    v.secondsPastEpoch);

            break;


        case PVATypeCode::String:

            if(path == "alarm.message")
                return writeString(
                    out,
                    v.alarmMessage);

            if(path == "display.description")
                return writeString(
                    out,
                    v.displayDescription);

            if(path == "display.units")
                return writeString(
                    out,
                    v.displayUnits);

            break;


        case PVATypeCode::StringArray:

            if(path == "display.form.choices")
            {
                if(!writeSize(
                        out,
                        static_cast<uint32_t>(
                            v.formChoices.size())))
                    return false;

                for(const std::string& choice :
                    v.formChoices)
                {
                    if(!writeString(out, choice))
                        return false;
                }

                return true;
            }

            break;


        case PVATypeCode::Bool:

            /*
             * NTScalar's only Bool leaf is valueAlarm.active, which is
             * stored in the NTScalar view rather than in a PVValue node.
             * Any other Bool path falls through to the "unsupported"
             * diagnostic below.
             */
            if(path == "valueAlarm.active")
            {
                uint8_t active =
                    v.valueAlarmActive ? 1 : 0;

                return out.writeU8(active);
            }


            break;


        case PVATypeCode::Struct:
            /*
             * Struct fields are handled by writePVField().
             */
            return false;


        default:
            break;
    }

    PVA_LOG(LogLevel::DEBUG,
        "ERROR: Unsupported NTScalar field: %s\n",
        path.c_str());

    return false;
}

/**
 * @brief Any value tree of the given type: the fields set in changed, in offset
 *        order.
 *
 * This is what records of every type use.
 */
bool Serialization::writeGenericPVValue(
    BufferWriter& out,
    const TypeDef& type,
    const PVValue& value,
    const BitSet& changed)
{
    const TypeDef::Field* root = type.root();

    if(root == nullptr)
        return false;

    for(const auto& child : root->children) {

        if(child == nullptr)
            continue;

        if(!writeGenericPVField(
                out,
                child.get(),
                value,
                changed,
                ""))
            return false;
    }

    return out.good();
}

/**
 * @brief One field and, for a structure, its members, with the encoding of each
 *        type code (scalars, strings, arrays with their size, unions with the
 *        selector, variant anys with their own type description).
 */
bool Serialization::writeGenericPVField(
    BufferWriter& out,
    const TypeDef::Field* field,
    const PVValue& value,
    const BitSet& changed,
    const std::string& path)
{
    if(field == nullptr)
        return false;

    std::string currentPath;

    if(path.empty())
        currentPath = field->name;
    else
        currentPath = path + "." + field->name;

    /*
     * ---------------------------------------------------------
     * Normal structure
     * ---------------------------------------------------------
     *
     * Structures themselves have no value bytes.
     * Walk their children.
     */
    if(field->type == PVATypeCode::Struct)
    {
        for(const auto& child : field->children)
        {
            if(child == nullptr)
                continue;

            if(!writeGenericPVField(
                    out,
                    child.get(),
                    value,
                    changed,
                    currentPath))
            {
                return false;
            }
        }

        return true;
    }

    /*
     * ---------------------------------------------------------
     * Structure Array
     * ---------------------------------------------------------
     *
     * The StructureArray field itself is the changed
     * BitSet field.
     *
     * Wire representation:
     *
     *     array size
     *     element 0 presence
     *     element 0 structure data
     *     element 1 presence
     *     element 1 structure data
     *     ...
     */
    if(field->type == PVATypeCode::StructureArray)
    {
        if(!changed.test(field->offset))
            return true;

        const PVValue::Node* node =
            value.find(currentPath);

        if(node == nullptr)
        {
            PVA_LOG(
                LogLevel::ERROR,
                "StructureArray not found: %s",
                currentPath.c_str());

            return false;
        }

        if(node->kind != PVValue::Kind::StructureArray)
        {
            PVA_LOG(
                LogLevel::ERROR,
                "Invalid StructureArray kind: %s",
                currentPath.c_str());

            return false;
        }

        const uint32_t count =
            static_cast<uint32_t>(
                node->structureArrayValue.size());

        /*
         * Array size
         */
        if(!Serialization::writeSize(
                out,
                count))
        {
            return false;
        }

        /*
         * Serialize every array element.
         */
        for(uint32_t i = 0; i < count; ++i)
        {
            const PVValue::Node& element =
                node->structureArrayValue[i];

            /*
             * Element present.
             *
             * 1 = non-null structure
             * 0 = null structure
             */
            if(!out.writeU8(1))
                return false;

            /*
             * Serialize members of this
             * structure-array element.
             */
            for(const auto& child : field->children)
            {
                if(child == nullptr)
                    continue;

                const PVValue::Node* childNode =
                    element.children.empty()
                    ? nullptr
                    : [&]() -> const PVValue::Node*
                    {
                        std::map<std::string,
                                 PVValue::Node>::const_iterator it =
                            element.children.find(child->name);

                        if(it == element.children.end())
                            return nullptr;

                        return &it->second;
                    }();

                if(childNode == nullptr)
                {
                    PVA_LOG(
                        LogLevel::ERROR,
                        "Missing StructureArray member: %s[%u].%s",
                        currentPath.c_str(),
                        i,
                        child->name.c_str());

                    return false;
                }

                switch(child->type)
                {
        case PVATypeCode::Union: case PVATypeCode::Variant:
        case PVATypeCode::BoolArray: case PVATypeCode::Int8Array: case PVATypeCode::UInt8Array:
        case PVATypeCode::Int16Array: case PVATypeCode::UInt16Array: case PVATypeCode::Int32Array:
        case PVATypeCode::UInt32Array: case PVATypeCode::Int64Array: case PVATypeCode::UInt64Array:
        case PVATypeCode::Float32Array:
                        if(!pvawire::writeValue(out, *child, childNode))
                            return false;
                        break;

                    case PVATypeCode::Bool:

                        if(childNode->kind !=
                           PVValue::Kind::Bool)
                            return false;

                        if(!out.writeU8(
                                childNode->boolValue ? 1 : 0))
                            return false;

                        break;

                    case PVATypeCode::Int32:

                        if(childNode->kind !=
                           PVValue::Kind::Int32)
                            return false;

                        if(!Serialization::writeLEInt32(
                                out,
                                childNode->int32Value))
                            return false;

                        break;

                    case PVATypeCode::Int64:

                        if(childNode->kind !=
                           PVValue::Kind::Int64)
                            return false;

                        if(!Serialization::writeLEInt64(
                                out,
                                childNode->int64Value))
                            return false;

                        break;

                    case PVATypeCode::Float64:

                        if(childNode->kind !=
                           PVValue::Kind::Float64)
                            return false;

                        if(!Serialization::writeLEDouble(
                                out,
                                childNode->float64Value))
                            return false;

                        break;

                    case PVATypeCode::String:

                        if(childNode->kind !=
                           PVValue::Kind::String)
                            return false;

                        if(!Serialization::writeString(
                                out,
                                childNode->stringValue))
                            return false;

                        break;

                    case PVATypeCode::StringArray:

                        if(childNode->kind !=
                           PVValue::Kind::StringArray)
                            return false;

                        if(!Serialization::writeSize(
                                out,
                                static_cast<uint32_t>(
                                    childNode->
                                    stringArrayValue.size())))
                            return false;

                        for(const std::string& s :
                            childNode->stringArrayValue)
                        {
                            if(!Serialization::writeString(
                                    out,
                                    s))
                                return false;
                        }

                        break;


                    case PVATypeCode::DoubleArray:

                        if(node->kind != PVValue::Kind::DoubleArray)
                            return false;

                        if(!Serialization::writeSize(
                                out,
                                static_cast<uint32_t>(
                                    node->doubleArrayValue.size())))
                            return false;

                        for(const double v :
                            node->doubleArrayValue)
                        {
                            if(!Serialization::writeLEDouble(
                                    out,
                                    v))
                                return false;
                        }

                        return true;

                    case PVATypeCode::Struct:

                        /*
                         * Limitation: a StructureArray element
                         * may contain only scalar and scalar-array
                         * fields; nested structures are rejected.
                         */
                        PVA_LOG(
                            LogLevel::ERROR,
                            "Nested Struct inside StructureArray "
                            "not yet supported: %s[%u].%s",
                            currentPath.c_str(),
                            i,
                            child->name.c_str());

                        return false;

                    case PVATypeCode::StructureArray:

                        /*
                         * Nested StructureArray will be
                         * added separately.
                         */
                        PVA_LOG(
                            LogLevel::ERROR,
                            "Nested StructureArray not yet supported: "
                            "%s[%u].%s",
                            currentPath.c_str(),
                            i,
                            child->name.c_str());

                        return false;

                    default:

                        return false;
                }
            }
        }

        return out.good();
    }

    /*
     * ---------------------------------------------------------
     * Primitive / normal array field
     * ---------------------------------------------------------
     */

    if(!changed.test(field->offset))
        return true;

    const PVValue::Node* node =
        value.find(currentPath);

    if(node == nullptr)
    {
        PVA_LOG(
            LogLevel::ERROR,
            "ERROR: PVValue field not found: %s",
            currentPath.c_str());

        return false;
    }

    switch(field->type)
    {
        case PVATypeCode::Union: case PVATypeCode::Variant:
        case PVATypeCode::BoolArray: case PVATypeCode::Int8Array: case PVATypeCode::UInt8Array:
        case PVATypeCode::Int16Array: case PVATypeCode::UInt16Array: case PVATypeCode::Int32Array:
        case PVATypeCode::UInt32Array: case PVATypeCode::Int64Array: case PVATypeCode::UInt64Array:
        case PVATypeCode::Float32Array:
            return pvawire::writeValue(out, *field, node);

        case PVATypeCode::Bool:

            if(node->kind != PVValue::Kind::Bool)
                return false;

            return out.writeU8(
                node->boolValue ? 1 : 0);

        case PVATypeCode::Int32:

            if(node->kind != PVValue::Kind::Int32)
                return false;

            return Serialization::writeLEInt32(
                out,
                node->int32Value);

        case PVATypeCode::Int64:

            if(node->kind != PVValue::Kind::Int64)
                return false;

            return Serialization::writeLEInt64(
                out,
                node->int64Value);

        case PVATypeCode::Float64:

            if(node->kind != PVValue::Kind::Float64)
                return false;

            return Serialization::writeLEDouble(
                out,
                node->float64Value);

        case PVATypeCode::String:

            if(node->kind != PVValue::Kind::String)
                return false;

            return Serialization::writeString(
                out,
                node->stringValue);

        case PVATypeCode::StringArray:

            if(node->kind != PVValue::Kind::StringArray)
                return false;

            if(!Serialization::writeSize(
                    out,
                    static_cast<uint32_t>(
                        node->stringArrayValue.size())))
                return false;

            for(const std::string& s :
                node->stringArrayValue)
            {
                if(!Serialization::writeString(
                        out,
                        s))
                    return false;
            }

            return true;

        case PVATypeCode::DoubleArray:
        {
            if(node->kind != PVValue::Kind::DoubleArray)
                return false;

            if(!Serialization::writeSize(
                    out,
                    static_cast<uint32_t>(
                        node->doubleArrayValue.size())))
                return false;

            for(size_t i = 0;
                i < node->doubleArrayValue.size();
                ++i)
            {
                if(!Serialization::writeLEDouble(
                        out,
                        node->doubleArrayValue[i]))
                    return false;
            }

            return true;
        }

        case PVATypeCode::Struct:
        case PVATypeCode::StructureArray:
            return true;

        default:

            PVA_LOG(
                LogLevel::ERROR,
                "ERROR: Unsupported generic field: %s",
                currentPath.c_str());

            return false;
    }
}
/** @brief Read a changed BitSet (the inverse of writeBitSet). */
bool Serialization::readBitSet(
    BufferReader& in,
    BitSet& bitset)
{
    uint32_t size = 0;

    if(!readSize(in, size))
        return false;

    bitset.clear();

    /* pvData writes whole 64-bit words in the message byte order and the
     * trailing bytes one by one. Little-endian words are plain bytes; a
     * big-endian word has its bytes reversed. */
    const bool big = in.byteOrder() == Endian::Big;
    const uint32_t wordBytes = (size / 8) * 8;
    for(uint32_t i = 0; i < size; ++i)
    {
        uint8_t byte = 0;

        if(!in.readU8(byte))
            return false;

        const uint32_t index = (big && i < wordBytes) ? (i / 8) * 8 + (7 - i % 8) : i;
        for(int bit = 0; bit < 8; ++bit)
        {
            if(byte & (1u << bit))
                bitset.set(index * 8 + bit);
        }
    }

    return in.good();
}


/**
 * @brief Read the fields set in changed into a value tree (the data of a PUT,
 *        or of a monitor update on the client side).
 *
 * Declared sizes are checked against the bytes received before anything is
 * allocated.
 */
bool Serialization::readGenericPVValue(
    BufferReader& in,
    const TypeDef& type,
    const BitSet& changed,
    PVValue& value)
{
    const TypeDef::Field* root = type.root();

    if(root == nullptr)
        return false;

    for(const auto& child : root->children)
    {
        if(child == nullptr)
            continue;

        if(!readGenericPVField(
                in,
                child.get(),
                changed,
                value,
                ""))
            return false;
    }

    return in.good();
}
/**
 * @brief Read a whole field (every member, no changed-bits): used for a
 *        structure whose bit is set, and for structure-array and union
 *        elements.
 */
bool Serialization::readGenericPVStructureNode(
    BufferReader& in,
    const TypeDef::Field* field,
    PVValue::Node& node)
{
    if(field == nullptr)
        return false;

    switch(field->type)
    {
        case PVATypeCode::Union: case PVATypeCode::Variant:
        case PVATypeCode::BoolArray: case PVATypeCode::Int8Array: case PVATypeCode::UInt8Array:
        case PVATypeCode::Int16Array: case PVATypeCode::UInt16Array: case PVATypeCode::Int32Array:
        case PVATypeCode::UInt32Array: case PVATypeCode::Int64Array: case PVATypeCode::UInt64Array:
        case PVATypeCode::Float32Array:
            return pvawire::readTypedValue(in, *field, node);

        case PVATypeCode::Struct:
        {
            node.kind = PVValue::Kind::Structure;

            for(const auto& child : field->children)
            {
                if(child == nullptr)
                    continue;

                PVValue::Node& childNode =
                    node.children[child->name];

                if(!readGenericPVStructureNode(
                        in,
                        child.get(),
                        childNode))
                {
                    return false;
                }
            }

            return true;
        }

        case PVATypeCode::StructureArray:
        {
            uint32_t count = 0;

            if(!Serialization::readSize(in, count))
                return false;
            if(!safeArrayCount(in, count, 1)) /* presence byte per element */
                return false;

            node.kind = PVValue::Kind::StructureArray;

            node.structureArrayValue.clear();
            node.structureArrayValue.resize(count);

            for(uint32_t i = 0; i < count; ++i)
            {
                uint8_t present = 0;

                if(!in.readU8(present))
                    return false;

                /*
                 * PVA structure-array element:
                 *
                 *   0 = null element
                 *   1 = present element
                 */
                if(present == 0)
                {
                    node.structureArrayValue[i].kind =
                        PVValue::Kind::None;

                    continue;
                }

                if(present != 1)
                    return false;

                PVValue::Node& element =
                    node.structureArrayValue[i];

                element.kind =
                    PVValue::Kind::Structure;

                for(const auto& child : field->children)
                {
                    if(child == nullptr)
                        continue;

                    PVValue::Node& childNode =
                        element.children[child->name];

                    if(!readGenericPVStructureNode(
                            in,
                            child.get(),
                            childNode))
                    {
                        return false;
                    }
                }
            }

            return true;
        }

        case PVATypeCode::Bool:
        {
            uint8_t v = 0;

            if(!in.readU8(v))
                return false;

            node.kind =
                PVValue::Kind::Bool;

            node.boolValue =
                (v != 0);

            return true;
        }

        case PVATypeCode::Int32:
        {
            int32_t v = 0;

            if(!Serialization::readLEInt32(in, v))
                return false;

            node.kind =
                PVValue::Kind::Int32;

            node.int32Value =
                v;

            return true;
        }

        case PVATypeCode::Int64:
        {
            uint32_t lo = 0;
            uint32_t hi = 0;

            if(!Serialization::readLE32(in, lo))
                return false;

            if(!Serialization::readLE32(in, hi))
                return false;
            if(in.byteOrder() == Endian::Big)
                std::swap(lo, hi);

            uint64_t raw =
                static_cast<uint64_t>(lo) |
                (static_cast<uint64_t>(hi) << 32);

            node.kind =
                PVValue::Kind::Int64;

            node.int64Value =
                static_cast<int64_t>(raw);

            return true;
        }

        case PVATypeCode::Float64:
        {
            uint32_t lo = 0;
            uint32_t hi = 0;

            if(!Serialization::readLE32(in, lo))
                return false;

            if(!Serialization::readLE32(in, hi))
                return false;
            if(in.byteOrder() == Endian::Big)
                std::swap(lo, hi);

            uint64_t raw =
                static_cast<uint64_t>(lo) |
                (static_cast<uint64_t>(hi) << 32);

            double v = 0.0;

            static_assert(
                sizeof(double) == sizeof(uint64_t),
                "double must be 64-bit");

            memcpy(
                &v,
                &raw,
                sizeof(v));

            node.kind =
                PVValue::Kind::Float64;

            node.float64Value =
                v;

            return true;
        }

        case PVATypeCode::String:
        {
            std::string v;

            if(!Serialization::readString(in, v))
                return false;

            node.kind =
                PVValue::Kind::String;

            node.stringValue =
                v;

            return true;
        }

        case PVATypeCode::StringArray:
        {
            uint32_t count = 0;

            if(!Serialization::readSize(in, count))
                return false;
            if(!safeArrayCount(in, count, 1)) /* minimum string length prefix */
                return false;

            node.kind =
                PVValue::Kind::StringArray;

            node.stringArrayValue.clear();
            node.stringArrayValue.reserve(count);

            for(uint32_t i = 0; i < count; ++i)
            {
                std::string v;

                if(!Serialization::readString(in, v))
                    return false;

                node.stringArrayValue.push_back(v);
            }

            return true;
        }

        case PVATypeCode::DoubleArray:
        {
            uint32_t count = 0;
            if(!Serialization::readSize(in, count))
                return false;
            if(!safeArrayCount(in, count, sizeof(double)))
                return false;
            node.kind = PVValue::Kind::DoubleArray;
            node.doubleArrayValue.clear();
            node.doubleArrayValue.reserve(count);
            for(uint32_t i = 0; i < count; ++i)
            {
                uint32_t lo = 0, hi = 0;
                if(!Serialization::readLE32(in, lo) ||
                   !Serialization::readLE32(in, hi))
                    return false;
                if(in.byteOrder() == Endian::Big)
                    std::swap(lo, hi);
                uint64_t raw = static_cast<uint64_t>(lo) |
                               (static_cast<uint64_t>(hi) << 32);
                double v = 0.0;
                memcpy(&v, &raw, sizeof(v));
                node.doubleArrayValue.push_back(v);
            }
            return true;
        }

        default:
            return false;
    }
}

/**
 * @brief One field of readGenericPVValue: skipped unless its bit (or a
 *        parent's) is set.
 */
bool Serialization::readGenericPVField(
    BufferReader& in,
    const TypeDef::Field* field,
    const BitSet& changed,
    PVValue& value,
    const std::string& path)
{
    if(field == nullptr)
        return false;

    std::string currentPath;

    if(path.empty())
        currentPath = field->name;
    else
        currentPath = path + "." + field->name;

    /*
     * Structure fields contain no value bytes.
     * Walk their children.
     */
    if(field->type == PVATypeCode::Struct)
    {
        for(const auto& child : field->children)
        {
            if(child == nullptr)
                continue;

            if(!readGenericPVField(
                    in,
                    child.get(),
                    changed,
                    value,
                    currentPath))
            {
                return false;
            }
        }

        return true;
    }

    /*
     * StructureArray is a complete value field.
     *
     * Its wire representation contains:
     *
     *   array size
     *   element presence
     *   structure contents
     *
     * Therefore it must be decoded as one complete field.
     */
    if(field->type == PVATypeCode::StructureArray)
    {
        if(!changed.test(field->offset))
            return true;

        PVValue::Node* node =
            value.ensureNode(currentPath);

        if(node == nullptr)
            return false;

        if(!readGenericPVStructureNode(
                in,
                field,
                *node))
        {
            return false;
        }

        return true;
    }

    /*
     * Only fields marked in the changed BitSet
     * have value data on the wire.
     */
    if(!changed.test(field->offset))
        return true;

    return readGenericPVLeaf(
        in,
        field,
        value,
        currentPath);
}

/** @brief One scalar, string or array field into the value tree. */
bool Serialization::readGenericPVLeaf(
    BufferReader& in,
    const TypeDef::Field* field,
    PVValue& value,
    const std::string& path)
{
    if(field == nullptr)
        return false;

    switch(field->type)
    {
        case PVATypeCode::Union: case PVATypeCode::Variant:
        case PVATypeCode::BoolArray: case PVATypeCode::Int8Array: case PVATypeCode::UInt8Array:
        case PVATypeCode::Int16Array: case PVATypeCode::UInt16Array: case PVATypeCode::Int32Array:
        case PVATypeCode::UInt32Array: case PVATypeCode::Int64Array: case PVATypeCode::UInt64Array:
        case PVATypeCode::Float32Array:
        {
            PVValue::Node* target = value.ensureNode(path);
            return target != nullptr && pvawire::readTypedValue(in, *field, *target);
        }

        case PVATypeCode::Bool:
        {
            uint8_t v = 0;

            if(!in.readU8(v))
                return false;

            return value.setBool(
                path,
                v != 0);
        }

        case PVATypeCode::Int32:
        {
            int32_t v = 0;

            if(!readLEInt32(in, v))
                return false;

            return value.setInt32(
                path,
                v);
        }

        case PVATypeCode::Int64:
        {
            uint32_t lo = 0;
            uint32_t hi = 0;

            if(!readLE32(in, lo))
                return false;

            if(!readLE32(in, hi))
                return false;
            if(in.byteOrder() == Endian::Big)
                std::swap(lo, hi);

            uint64_t raw =
                static_cast<uint64_t>(lo) |
                (static_cast<uint64_t>(hi) << 32);

            return value.setInt64(
                path,
                static_cast<int64_t>(raw));
        }

        case PVATypeCode::Float64:
        {
            uint32_t lo = 0;
            uint32_t hi = 0;

            if(!readLE32(in, lo))
                return false;

            if(!readLE32(in, hi))
                return false;
            if(in.byteOrder() == Endian::Big)
                std::swap(lo, hi);

            uint64_t raw =
                static_cast<uint64_t>(lo) |
                (static_cast<uint64_t>(hi) << 32);

            double v = 0.0;

            static_assert(
                sizeof(double) == sizeof(uint64_t),
                "double must be 64-bit");

            memcpy(
                &v,
                &raw,
                sizeof(v));

            return value.setFloat64(
                path,
                v);
        }

        case PVATypeCode::String:
        {
            std::string v;

            if(!readString(in, v))
                return false;

            return value.setString(
                path,
                v);
        }

        case PVATypeCode::StringArray:
        {
            uint32_t count = 0;

            if(!readSize(in, count))
                return false;
            if(!safeArrayCount(in, count, 1))
                return false;

            std::vector<std::string> values;

            values.reserve(count);

            for(uint32_t i = 0; i < count; ++i)
            {
                std::string v;

                if(!readString(in, v))
                    return false;

                values.push_back(v);
            }

            return value.setStringArray(
                path,
                values);
        }
        case PVATypeCode::DoubleArray:
        {
            uint32_t count = 0;

            if(!readSize(in, count))
                return false;
            if(!safeArrayCount(in, count, sizeof(double)))
                return false;

            std::vector<double> values;
            values.reserve(count);

            for(uint32_t i = 0; i < count; ++i)
            {
                uint32_t lo = 0;
                uint32_t hi = 0;

                if(!readLE32(in, lo))
                    return false;

                if(!readLE32(in, hi))
                    return false;
                if(in.byteOrder() == Endian::Big)
                    std::swap(lo, hi);

                uint64_t raw =
                    static_cast<uint64_t>(lo) |
                    (static_cast<uint64_t>(hi) << 32);

                double v = 0.0;

                static_assert(
                    sizeof(double) == sizeof(uint64_t),
                    "double must be 64-bit");

                memcpy(
                    &v,
                    &raw,
                    sizeof(v));

                values.push_back(v);
            }

            return value.setDoubleArray(
                path,
                values);
        }
        case PVATypeCode::Struct:
            return true;

        default:
            PVA_LOG(
                LogLevel::ERROR,
                "ERROR: Unsupported generic read field: %s",
                path.c_str());

            return false;
    }
}


