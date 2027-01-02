/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file DBCrypto.h
 * @brief DBLayer: the few hash functions database logins need, without a crypto
 *        library (so the network backends build on any PARAS target).
 *
 *   md5Hex           PostgreSQL "md5" password authentication
 *   sha256, hmacSha256, pbkdf2Sha256
 *                    PostgreSQL SCRAM-SHA-256 (RFC 5802 / RFC 7677)
 *   base64Encode/Decode
 *   randomBytes      client nonce (/dev/urandom where present, else a
 *                    time-seeded generator: a nonce must be unique, not secret)
 *
 * Not for anything else: no constant-time guarantees.
 */
#ifndef PARAS_DBCRYPTO_H
#define PARAS_DBCRYPTO_H

#include <cstdint>
#include <string>

namespace paras {
namespace db {
namespace crypto {

std::string md5Hex(const std::string& data);
std::string sha256(const std::string& data);                       ///< 32 raw bytes
std::string hmacSha256(const std::string& key, const std::string& data);
std::string pbkdf2Sha256(const std::string& password, const std::string& salt, unsigned iterations);
std::string base64Encode(const std::string& data);
bool base64Decode(const std::string& text, std::string& out);
std::string randomBytes(std::size_t count);
std::string toHex(const std::string& bytes);

} // namespace crypto
} // namespace db
} // namespace paras

#endif
