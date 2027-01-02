/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file EpicsFieldNames.h
 * @brief The field names EPICS 7 gives each record type (dbCommon plus the
 *        type's own fields, from the base .dbd files). dbLoadRecords checks
 *        every field a .db sets against this table, as EPICS does, and stops at
 *        an unknown one.
 */
#ifndef PARAS_EPICS_FIELD_NAMES_H
#define PARAS_EPICS_FIELD_NAMES_H

#include <string>
#include <vector>

namespace paras {

/*
 * The field names of the EPICS 7 record types PARAS implements (dbCommon plus
 * each type's own .dbd), so a database can be checked as EPICS dbLoadRecords
 * checks it: a field the type does not have is an error, not ignored.
 *
 * App record types (ParasModule recordType) may declare their fields with
 * declareRecordFields(); a type with no declaration (and PARAS's own
 * structure types, whose fields describe the structure) is not checked.
 */

/** @brief True if the type's field names are known (then it is checked). */
bool recordFieldsKnown(const std::string& type);
bool isRecordField(const std::string& type, const std::string& field);

/**
 * @brief An App record type's own fields, space-separated ("KX KY XOFF");
 *        dbCommon is added.
 *
 * Returns false if the type was declared before.
 */
bool declareRecordFields(const std::string& type, const std::string& fields);

/**
 * @brief The fields of `fields` that `type` does not have, if its names are
 *        known.
 */
std::vector<std::string> unknownRecordFields(const std::string& type,
                                             const std::vector<std::string>& fields);

} // namespace paras

#endif
