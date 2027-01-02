/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_CA_RECORD_VIEW_H
#define PARAS_CA_RECORD_VIEW_H

/**
 * @file CARecordView.h
 * @brief How PARAS records look to Channel Access clients.
 *
 * A CA channel is a record name, optionally with a field: "LIM:AI" (the
 * same as "LIM:AI.VAL"), "LIM:AI.EGU", "LIM:AI.SEVR". PARAS stores a record
 * as a PVValue tree (NTScalar, NTEnum, NTScalarArray); this class maps that
 * tree onto CA's view:
 *
 *   VAL channel   value + DBR metadata: alarm (STAT/SEVR), time stamp
 *                 (EPICS epoch), units, precision, display / control /
 *                 alarm limits, enum strings, record type (DBR_CLASS_NAME)
 *   field channel one EPICS field, read from where PARAS keeps it:
 *                 DESC EGU PREC HOPR LOPR DRVH DRVL HIHI HIGH LOW LOLO
 *                 HHSV HSV LSV LLSV HYST SEVR STAT NAME RTYP DTYP
 *                 ZNAM ONAM (bi/bo) NELM NORD (waveform)
 *                 RVAL ROFF ESLO EOFF ASLO AOFF LINR (ai/ao)
 *                 ZRST..FFST ZRVL..FFVL ZRSV..FFSV UNSV COSV (mbbi/mbbo)
 *                 RVAL NOBT MASK SHFT (mbb records), B0..B1F (mbb*Direct;
 *                 writable on mbboDirect)
 *
 * Served record kinds: double (ai, ao), long (longin, longout), enum (bi,
 * bo), double array (waveform), string. Structure and NTNDArray records
 * have no CA representation and are not served (searches are not answered).
 *
 * VAL (and the bits of an mbboDirect) are writable; a put goes through
 * IProcessVariable::put (PARASIOC),
 * exactly like a PVA put: write, process, forward link.
 *
 * All record access happens under PVDatabase::withRecord (the record lock).
 */

#include "CADbr.h"

#include <cstddef>
#include <cstdint>
#include <string>

class PVDatabase;
class PARASIOC;

namespace paras {
namespace ca {

/**
 * @brief The kind of value a record has, which decides its native DBR type.
 */
enum RecordKind { KIND_NONE, KIND_DOUBLE, KIND_LONG, KIND_ENUM, KIND_DOUBLE_ARRAY, KIND_STRING };

/** @brief The record fields CA serves, beyond VAL. */
enum FieldId {
    F_VAL, F_DESC, F_EGU, F_PREC, F_HOPR, F_LOPR, F_DRVH, F_DRVL,
    F_HIHI, F_HIGH, F_LOW, F_LOLO, F_HHSV, F_HSV, F_LSV, F_LLSV, F_HYST,
    F_SEVR, F_STAT, F_NAME, F_RTYP, F_DTYP, F_ZNAM, F_ONAM, F_NELM, F_NORD,
    F_STORE,   ///< a field kept in PVRecord::fields (RVAL, ESLO, ZRST, ...)
    F_BIT,     ///< bit Bn of an mbbiDirect / mbboDirect value
    F_PROC     ///< writing anything processes the record (EPICS .PROC)
};

/**
 * @brief What a CA channel name resolved to: record, field, kind, native DBR
 *        type, element count and access rights.
 */
struct ChannelInfo
{
    std::string record;     ///< record name, without field
    FieldId     field;
    RecordKind  kind;       ///< kind of the record's value
    uint16_t    nativeType; ///< DBR_STRING .. DBR_DOUBLE
    uint32_t    maxCount;   ///< element count limit (NELM for arrays, else 1)
    uint32_t    rights;     ///< kAccessRead | kAccessWrite
    std::string storeField; ///< F_STORE: the field name
    int         storeKind;  ///< F_STORE: 0 string, 1 long, 2 double, 3 severity, 4 LINR
    int         bit;        ///< F_BIT: 0..31

    /** @brief An unresolved channel (VAL of no record, no rights). */
    ChannelInfo()
        : record(), field(F_VAL), kind(KIND_NONE), nativeType(0),
          maxCount(1), rights(0), storeField(), storeKind(0), bit(0)
    {
    }
};

/**
 * @brief The records as Channel Access sees them: channel names resolved to
 *        records and fields, values read into DBR replies and puts written back
 *        through the IOC.
 *
 * The CA server talks only to this class, never to PVRecord directly.
 */
class CARecordView
{
public:
    CARecordView(PVDatabase& database, PARASIOC& ioc);

    /**
     * @brief Resolve a channel name.
     *
     * False if no such record or field, or if the record has no CA
     * representation.
     */
    bool describe(const std::string& channelName, ChannelInfo& out) const;

    /**
     * @brief Access security: narrow a described channel's rights (kAccessRead,
     *        kAccessWrite) to what the client (CLIENT_NAME user, HOST_NAME
     *        host) is allowed by the IOC's .acf for this record and field.
     */
    void applyAccessSecurity(const std::string& channelName, ChannelInfo& info,
                             const std::string& user, const std::string& host) const;

    /**
     * @brief Current state of a channel.
     *
     * Returns ECA_NORMAL, or ECA_DISCONN if the record is gone.
     */
    uint32_t read(const ChannelInfo& channel, DbrSource& out) const;

    /**
     * @brief Put `count` elements of DBR `type`.
     *
     * Returns ECA_NORMAL, ECA_NOWTACCESS (not writable), a decodePut() error,
     * or ECA_PUTFAIL (rejected by the record: bad enum index, record support
     * refused, ...).
     */
    uint32_t write(const ChannelInfo& channel, uint16_t type, uint32_t count,
                   const uint8_t* payload, std::size_t len) const;

    /**
     * @brief Element count to send for a request of `requested` elements (0 =
     *        "whatever the record holds", CA 4.13).
     */
    uint32_t replyCount(const ChannelInfo& channel, const DbrSource& src,
                        uint32_t requested) const;

private:
    PVDatabase& database_;
    PARASIOC&   ioc_;
};

/**
 * @brief EPICS alarm condition (STAT) for a PARAS alarm message: "UDF" -> 17,
 *        "HIHI" -> 3, "" or "NO_ALARM" -> 0. Unknown messages map to SOFT (15)
 *        when the severity is non-zero, else 0.
 */
int16_t alarmConditionFromMessage(const std::string& message, int32_t severity);

/**
 * @brief POSIX seconds -> EPICS-epoch seconds, clamped to 0 .. 2^32-1 (a record
 *        that was never processed has time 0, which is before 1990).
 */
uint32_t epicsSeconds(int64_t posixSeconds);

} // namespace ca
} // namespace paras

#endif
