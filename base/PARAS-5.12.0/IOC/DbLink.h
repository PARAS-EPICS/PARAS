/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_DB_LINK_H
#define PARAS_DB_LINK_H

/**
 * @file DbLink.h
 * @brief EPICS database link text, as in INP, OUT, DOL, INPA, LNK1, ...:
 *
 *   ""                      no link
 *   "1.5", "0x30", "\"text\""   CONSTANT
 *   "@..."                  hardware address (for device support)
 *   "REC[.FIELD] [PP|NPP|CA|CP|CPP] [MS|NMS|MSS|MSI]"   database link
 *
 * Database links default to NPP NMS and to the VAL field. CA links are
 * treated as database links to a record in this IOC.
 */

#include <string>

namespace paras {

/**
 * @brief Example: INP "PSU:CURR PP MS" is a DATABASE link to record PSU:CURR,
 *        field VAL; PP processes PSU:CURR first if it is passive; MS gives this
 *        record PSU:CURR's alarm severity (as a LINK alarm).
 */
struct DbLink
{
    /**
     * @brief What the link text is: empty, a constant, a hardware address
     *        (@..., #...) or another record.
     */
    enum Type { NONE, CONSTANT, HARDWARE, DATABASE };
    Type        type;
    std::string text;      ///< as written
    std::string record;    ///< DATABASE: target record
    std::string field;     ///< DATABASE: target field (VAL by default)
    bool        pp;        ///< process passive (PP)
    bool        cp;        ///< process this record when the target posts (CP)
    bool        cpp;       ///< CP, but only if this record is passive (CPP)
    bool        ms;        ///< maximize severity (MS, MSS, MSI)
    /**
     * @brief Which one, as EPICS: MS the source's severity as a LINK alarm; MSI
     *        only when the source is INVALID; MSS the severity and the source's
     *        status and message.
     */
    enum MsMode { MS_NONE, MS_MS, MS_MSS, MS_MSI };
    MsMode      msMode;
    double      number;    ///< CONSTANT: numeric value (if numeric)
    bool        isNumber;  ///< CONSTANT: parsed as a number

    /** @brief An empty link. */
    DbLink()
        : type(NONE), text(), record(), field("VAL"), pp(false), cp(false),
          cpp(false), ms(false), msMode(MS_NONE), number(0.0), isNumber(false)
    {
    }
};

/**
 * @brief Parse link text.
 *
 * False (with `error` set) for malformed database links.
 */
bool parseDbLink(const std::string& text, DbLink& out, std::string& error);

} // namespace paras

#endif
