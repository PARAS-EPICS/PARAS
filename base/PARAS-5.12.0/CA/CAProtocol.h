/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_CA_PROTOCOL_H
#define PARAS_CA_PROTOCOL_H

/**
 * @file CAProtocol.h
 * @brief Channel Access protocol constants.
 *
 * Values follow EPICS Base caProto.h, caerr.h and db_access.h, which are
 * what EPICS 7 clients (libca, pyepics, Phoebus) actually use. Where the
 * public protocol specification disagrees with Base, Base wins; the
 * differences are noted next to the constant.
 */

#include <cstdint>

namespace paras {
namespace ca {

/**
 * @brief Protocol version this server implements (CA 4.13, EPICS Base >=
 *        3.14.12).
 */
const uint16_t kMinorVersion = 13;

/** @brief Minor versions that enable features. */
const uint16_t kMinorExtendedHeader = 9;   ///< payload > 0x3FF0 or count > 0xFFFF
const uint16_t kMinorTcpSearch      = 12;  ///< CA_PROTO_SEARCH on a circuit
const uint16_t kMinorDynamicArray   = 13;  ///< count 0 in get/monitor requests

/** @brief Default ports (CA_SERVER_PORT, CA_REPEATER_PORT). */
const uint16_t kServerPort   = 5064;
const uint16_t kRepeaterPort = 5065;   ///< beacons are sent here

/** @brief Commands. */
enum Command : uint16_t
{
    CMD_VERSION        = 0,
    CMD_EVENT_ADD      = 1,
    CMD_EVENT_CANCEL   = 2,
    CMD_READ           = 3,   ///< deprecated
    CMD_WRITE          = 4,
    CMD_SNAPSHOT       = 5,   ///< obsolete
    CMD_SEARCH         = 6,
    CMD_BUILD          = 7,   ///< obsolete
    CMD_EVENTS_OFF     = 8,
    CMD_EVENTS_ON      = 9,
    CMD_READ_SYNC      = 10,  ///< deprecated
    CMD_ERROR          = 11,
    CMD_CLEAR_CHANNEL  = 12,
    CMD_RSRV_IS_UP     = 13,  ///< beacon
    CMD_NOT_FOUND      = 14,
    CMD_READ_NOTIFY    = 15,
    CMD_READ_BUILD     = 16,  ///< obsolete
    CMD_REPEATER_CONFIRM  = 17,
    CMD_CREATE_CHAN    = 18,
    CMD_WRITE_NOTIFY   = 19,
    CMD_CLIENT_NAME    = 20,
    CMD_HOST_NAME      = 21,
    CMD_ACCESS_RIGHTS  = 22,
    CMD_ECHO           = 23,
    CMD_REPEATER_REGISTER = 24,
    CMD_SIGNAL         = 25,  ///< obsolete
    CMD_CREATE_CH_FAIL = 26,
    CMD_SERVER_DISCONN = 27
};

/** @brief Search reply flag (header data type field of CA_PROTO_SEARCH). */
const uint16_t kDoReply   = 10;
const uint16_t kDontReply = 5;

/** @brief Monitor mask (DBE_*). */
const uint16_t DBE_VALUE    = 1;
const uint16_t DBE_LOG      = 2;
const uint16_t DBE_ALARM    = 4;
const uint16_t DBE_PROPERTY = 8;

/** @brief Access rights bits. */
const uint32_t kAccessRead  = 1;
const uint32_t kAccessWrite = 2;

/**
 * @brief ECA status codes: (message number << 3) | severity, as in caerr.h.
 *
 * Severity: 0 warning, 1 success, 2 error, 3 info, 4 severe, 6 fatal.
 */
const uint32_t ECA_NORMAL      = 1;    ///< success, 0
const uint32_t ECA_ALLOCMEM    = 48;   ///< warning, 6
const uint32_t ECA_TOLARGE     = 72;   ///< warning, 9
const uint32_t ECA_NOSUPPORT   = 88;   ///< warning, 11
const uint32_t ECA_STRTOBIG    = 96;   ///< warning, 12
const uint32_t ECA_BADTYPE     = 114;  ///< error, 14
const uint32_t ECA_INTERNAL    = 142;  ///< fatal, 17
const uint32_t ECA_GETFAIL     = 152;  ///< warning, 19
const uint32_t ECA_PUTFAIL     = 160;  ///< warning, 20
const uint32_t ECA_ADDFAIL     = 168;  ///< warning, 21
const uint32_t ECA_BADCOUNT    = 176;  ///< warning, 22
const uint32_t ECA_BADSTR      = 186;  ///< error, 23
const uint32_t ECA_DISCONN     = 192;  ///< warning, 24
const uint32_t ECA_BADMONID    = 242;  ///< error, 30
const uint32_t ECA_BADMASK     = 330;  ///< error, 41
const uint32_t ECA_NORDACCESS  = 368;  ///< warning, 46
const uint32_t ECA_NOWTACCESS  = 376;  ///< warning, 47
const uint32_t ECA_NOCONVERT   = 400;  ///< warning, 50
const uint32_t ECA_BADCHID     = 410;  ///< error, 51

/** @brief DBR type identifiers. */
enum DbrType : uint16_t
{
    DBR_STRING = 0, DBR_SHORT = 1, DBR_FLOAT = 2, DBR_ENUM = 3,
    DBR_CHAR = 4, DBR_LONG = 5, DBR_DOUBLE = 6,
    DBR_STS_STRING = 7, DBR_STS_SHORT = 8, DBR_STS_FLOAT = 9, DBR_STS_ENUM = 10,
    DBR_STS_CHAR = 11, DBR_STS_LONG = 12, DBR_STS_DOUBLE = 13,
    DBR_TIME_STRING = 14, DBR_TIME_SHORT = 15, DBR_TIME_FLOAT = 16, DBR_TIME_ENUM = 17,
    DBR_TIME_CHAR = 18, DBR_TIME_LONG = 19, DBR_TIME_DOUBLE = 20,
    DBR_GR_STRING = 21, DBR_GR_SHORT = 22, DBR_GR_FLOAT = 23, DBR_GR_ENUM = 24,
    DBR_GR_CHAR = 25, DBR_GR_LONG = 26, DBR_GR_DOUBLE = 27,
    DBR_CTRL_STRING = 28, DBR_CTRL_SHORT = 29, DBR_CTRL_FLOAT = 30, DBR_CTRL_ENUM = 31,
    DBR_CTRL_CHAR = 32, DBR_CTRL_LONG = 33, DBR_CTRL_DOUBLE = 34,
    DBR_PUT_ACKT = 35, DBR_PUT_ACKS = 36, DBR_STSACK_STRING = 37, DBR_CLASS_NAME = 38
};
const uint16_t kLastDbrType = DBR_CLASS_NAME;

/** @brief Sizes from db_access.h. */
const unsigned kMaxStringSize     = 40;   ///< MAX_STRING_SIZE
const unsigned kMaxUnitsSize      = 8;    ///< MAX_UNITS_SIZE
const unsigned kMaxEnumStringSize = 26;   ///< MAX_ENUM_STRING_SIZE
const unsigned kMaxEnumStates     = 16;   ///< MAX_ENUM_STATES

/**
 * @brief Seconds between the POSIX epoch (1970) and the EPICS epoch (1990).
 */
const uint32_t kEpicsEpochOffset = 631152000u;

} // namespace ca
} // namespace paras

#endif
