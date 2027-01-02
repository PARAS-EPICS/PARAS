/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PVA_WIRE_H
#define PVA_WIRE_H

/**
 * @file PVAWire.h
 * @brief PVA wire codec for introspection data (FieldDesc) and complete values
 *        ("PVField with type"), as used by GET_FIELD and RPC.
 *
 * PARAS announces little-endian byte order in its handshake, so everything
 * here is little-endian. Sizes follow the pvData rules: one byte for 0-253,
 * 0xFE followed by an int32 for larger values, 0xFF for null.
 *
 * Decoding builds a WireField tree, independent of TypeDef, so that any
 * client-supplied structure (for example an NTURI from pvcall) can be read,
 * including types PARAS does not store (int8/16, unsigned, float). Numbers
 * are widened into PVValue nodes: integers to Int32/Int64, floats to Float64.
 */

#include <stdint.h>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "BufferReader.h"
#include "BufferWriter.h"
#include "PVValue.h"
#include "TypeDef.h"

namespace pvawire {

// ---- Primitive encoding -----------------------------------------------------
bool writeLE16(BufferWriter& out, uint16_t value);
bool writeLE32(BufferWriter& out, uint32_t value);
bool writeLE64(BufferWriter& out, uint64_t value);
bool writeSize(BufferWriter& out, uint32_t size);
bool writeString(BufferWriter& out, const std::string& text);

bool readLE16(BufferReader& in, uint16_t& value);
bool readLE32(BufferReader& in, uint32_t& value);
bool readLE64(BufferReader& in, uint64_t& value);
/** @brief size < 0 means null. */
bool readSize(BufferReader& in, int64_t& size);
bool readString(BufferReader& in, std::string& text);

// ---- Status -------------------------------------------------------------------
/** @brief The kind of a pvAccess Status: OK, warning, error or fatal. */
enum StatusType { STATUS_OK = 0, STATUS_WARNING = 1, STATUS_ERROR = 2, STATUS_FATAL = 3 };
/**
 * @brief OK is the single byte 0xFF; others are type, message and (empty) call
 *        tree.
 */
bool writeStatus(BufferWriter& out, StatusType type, const std::string& message = std::string());

// ---- Introspection --------------------------------------------------------------
/**
 * @brief A field description (introspection) received from a client: type code,
 *        type ID, members, element type, bound.
 *
 * Built by readFieldDesc() from the wire and kept in the connection's
 * IntrospectionCache, so a later message can refer to it by ID.
 */
struct WireField
{
    uint8_t code;              ///< pvData type code (0x80 structure, 0x43 double, ...)
    std::string id;            ///< structure / union type ID
    std::vector<std::pair<std::string, std::shared_ptr<WireField> > > fields;
    std::shared_ptr<WireField> element;  ///< structure array element
    uint32_t boundedSize;      ///< fixed or bounded arrays and strings
    /** @brief Not yet read: code 0xFF, the pvData "null" marker. */
    WireField() : code(0xFF), boundedSize(0) {}
};

/**
 * @brief Per-connection cache for the 0xFD (define) / 0xFE (reference)
 *        encodings.
 */
typedef std::map<uint16_t, std::shared_ptr<WireField> > IntrospectionCache;

/**
 * @brief Reads a FieldDesc.
 *
 * `field` is null for the null type (0xFF).
 */
bool readFieldDesc(BufferReader& in, IntrospectionCache& cache, std::shared_ptr<WireField>& field);

/** @brief Reads the data of a field described by `field` into `node`. */
bool readValue(BufferReader& in, const WireField& field, IntrospectionCache& cache, PVValue::Node& node);

/**
 * @brief Reads a "PVField with type" (FieldDesc followed by complete data).
 *
 * An empty value is returned for the null type.
 */
bool readFieldWithType(BufferReader& in, IntrospectionCache& cache, PVValue& value);

/** @brief Writes a TypeDef field's FieldDesc. */
bool writeFieldDesc(BufferWriter& out, const TypeDef::Field& field);

/**
 * @brief Writes the complete data of `field` taken from `node` (missing members
 *        are written as zero/empty).
 */
bool writeValue(BufferWriter& out, const TypeDef::Field& field, const PVValue::Node* node);

/** @brief Writes FieldDesc and complete data of a whole value. */
bool writeFieldWithType(BufferWriter& out, const TypeDef& type, const PVValue& value);

/** @brief FieldDesc of a TypeDef field as a WireField (for decoding). */
std::shared_ptr<WireField> toWireField(const TypeDef::Field& field);

/**
 * @brief Decodes data of a TypeDef field (unions, variants, typed arrays) into
 *        `node`, in the reader's byte order.
 */
bool readTypedValue(BufferReader& in, const TypeDef::Field& field, PVValue::Node& node);

/**
 * @brief Text form of a scalar node (string, number or bool); empty for others.
 */
std::string nodeText(const PVValue::Node& node);

} // namespace pvawire

#endif
