/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file DBRecord.h
 * @brief DBRecordDef: one record as read from a .db file (type, name, fields,
 *        info items, aliases).
 */
#ifndef DBRECORD_H
#define DBRECORD_H

#include <map>
#include <vector>
#include <string>

/**
 * @brief One record as read from a .db file: type, name, fields as text,
 *        optional field types, info items and aliases.
 *
 * PVRecordFactory turns it into a PVRecord.
 */
struct DBRecordDef
{
    std::string type;
    std::string name;

    std::map<std::string, std::string> fields;

    /**
     * @brief Optional per-field type, only populated for fields written using
     *        the three-argument form:
     *
     *     field(field_name, field_type, field_value)
     *
     * A field with no entry here was written with the ordinary
     * two-argument form field(field_name, field_value); record
     * types with a fixed, hardcoded schema (ai, ao, waveform, ...)
     * never need this. It exists so a record type can describe an
     * arbitrary structure and have PVRecordFactory build the
     * TypeDef schema generically instead of via bespoke C++.
     */
    std::map<std::string, std::string> fieldTypes;

    /**
     * @brief info(name, value) items of the record, by name.
     *
     * A value may be a string or a JSON object written inline, as EPICS 7
     * allows:
     *
     *     info(Q:group, { "GRP": { "a.b": { "+channel": "VAL" } } })
     *
     * The JSON text is kept as written (IOC/GroupPV parses Q:group).
     */
    std::map<std::string, std::string> info;

    /**
     * @brief Other names of the record: alias("NAME") inside the record, or
     *        alias("RECORD", "NAME") after it, as in EPICS.
     *
     * Every lookup (PVA and CA channels, links) accepts them; the record keeps
     * its own name.
     */
    std::vector<std::string> aliases;
};

#endif
