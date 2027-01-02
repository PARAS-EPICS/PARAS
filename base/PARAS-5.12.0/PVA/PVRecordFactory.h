/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PVRECORDFACTORY_H
#define PVRECORDFACTORY_H

#include "DBRecord.h"
#include "PVRecord.h"

#include <string>

// Turns a record of the .db (DBRecordDef: type, name, fields) into a
// PVRecord with its pvAccess structure and initial values. This decides
// what clients see: an ai becomes an NTScalar double with alarm, timeStamp,
// display and control; an App type adds its own fields (createAnalogScalar
// with a SchemaExtension, as support/bpm does).
class PVRecordFactory
{
public:
    /* Build the PV structure and initial value for one record of the .db
     * file. Built-in types are handled here; other types are looked up in
     * the table filled by registerRecordType(). */
    static bool create(
        const DBRecordDef& def,
        PVRecord& record);

    /* Adds a record type without editing this factory: `create` builds the
     * record's TypeDef and initial PVValue. Call at startup, before the
     * database is loaded (PARAS_registerRecordDeviceDriver() does this for
     * the compiled-in types). Returns false for an empty name, a null
     * function, a built-in type or a name that is already registered. */
    typedef bool (*CreateFunction)(const DBRecordDef& def, PVRecord& record);
    static bool registerRecordType(const std::string& type, CreateFunction create);
    /* True for a type added with registerRecordType() (an App's record
     * type), false for the core's own. */
    static bool isRegisteredType(const std::string& type);

    /* Adds fields to a layout before its offsets are fixed. A plain
     * function pointer, so a named function works as well as a
     * capture-free lambda. */
    typedef void (*SchemaExtension)(TypeDef& type, TypeDef::Field* root);

    /* The ai/ao layout (epics:nt/NTScalar:1.0 with a double value, alarm,
     * timeStamp, display, control and valueAlarm, initialised from VAL,
     * DESC, EGU, PREC, LOLO/LOW/HIGH/HIHI, their severities and HYST),
     * with optional extra fields. Lets a new analog record type reuse the
     * standard layout so every NTScalar client understands it. */
    static bool createAnalogScalar(
        const DBRecordDef& def,
        PVRecord& record,
        SchemaExtension extend = 0);

    /* A field of the record definition, or `fallback` when it is absent. */
    static std::string field(
        const DBRecordDef& def,
        const std::string& name,
        const std::string& fallback = std::string());

private:
    /* create() without the exception boundary (create() reports any
     * conversion error with the record name instead of throwing). */
    static bool createUnchecked(const DBRecordDef& def, PVRecord& record);
};

#endif
