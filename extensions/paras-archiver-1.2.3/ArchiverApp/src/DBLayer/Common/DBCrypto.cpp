// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file DBCrypto.cpp
 * @brief DBLayer: MD5 (RFC 1321), SHA-256 (FIPS 180-4), HMAC (RFC 2104), PBKDF2
 *        (RFC 8018) and base64 (RFC 4648).
 *
 * See DBCrypto.h.
 */
#include "DBCrypto.h"

#include <chrono>
#include <cstdio>
#include <cstring>

namespace paras {
namespace db {
namespace crypto {

namespace {

/** @brief Rotate left by `n` bits. */
inline uint32_t rotl(uint32_t x, unsigned n) { return (x << n) | (x >> (32 - n)); }
/** @brief Rotate right by `n` bits. */
inline uint32_t rotr(uint32_t x, unsigned n) { return (x >> n) | (x << (32 - n)); }

} // namespace

// ---- MD5 -------------------------------------------------------------------------

/**
 * @brief Hash and encoding functions the database logins need (PostgreSQL MD5
 *        and SCRAM-SHA-256 authentication), written here so no crypto library
 *        is required.
 *
 * They are used only for logins, not to protect data.
 */
std::string md5Hex(const std::string& data)
{
    static const uint32_t K[64] = {
        0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
        0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
        0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
        0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
        0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
        0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
        0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
        0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391};
    static const unsigned R[64] = {7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
                                   5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20,
                                   4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
                                   6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21};
    uint32_t h[4] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};
    std::string m = data;
    const uint64_t bits = static_cast<uint64_t>(data.size()) * 8;
    m += static_cast<char>(0x80);
    while(m.size() % 64 != 56)
        m += '\0';
    for(int i = 0; i < 8; ++i)
        m += static_cast<char>((bits >> (8 * i)) & 0xff);
    for(std::size_t off = 0; off < m.size(); off += 64)
    {
        uint32_t w[16];
        for(int i = 0; i < 16; ++i)
        {
            const unsigned char* p = reinterpret_cast<const unsigned char*>(m.data() + off + 4 * i);
            w[i] = p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<uint32_t>(p[3]) << 24);
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
        for(unsigned i = 0; i < 64; ++i)
        {
            uint32_t f;
            unsigned g;
            if(i < 16) { f = (b & c) | (~b & d); g = i; }
            else if(i < 32) { f = (d & b) | (~d & c); g = (5 * i + 1) % 16; }
            else if(i < 48) { f = b ^ c ^ d; g = (3 * i + 5) % 16; }
            else { f = c ^ (b | ~d); g = (7 * i) % 16; }
            const uint32_t tmp = d;
            d = c;
            c = b;
            b = b + rotl(a + f + K[i] + w[g], R[i]);
            a = tmp;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d;
    }
    std::string raw;
    for(int i = 0; i < 4; ++i)
        for(int j = 0; j < 4; ++j)
            raw += static_cast<char>((h[i] >> (8 * j)) & 0xff);
    return toHex(raw);
}

// ---- SHA-256 ---------------------------------------------------------------------

std::string sha256(const std::string& data)
{
    static const uint32_t K[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
        0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
        0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    std::string m = data;
    const uint64_t bits = static_cast<uint64_t>(data.size()) * 8;
    m += static_cast<char>(0x80);
    while(m.size() % 64 != 56)
        m += '\0';
    for(int i = 7; i >= 0; --i)
        m += static_cast<char>((bits >> (8 * i)) & 0xff);
    for(std::size_t off = 0; off < m.size(); off += 64)
    {
        uint32_t w[64];
        for(int i = 0; i < 16; ++i)
        {
            const unsigned char* p = reinterpret_cast<const unsigned char*>(m.data() + off + 4 * i);
            w[i] = (static_cast<uint32_t>(p[0]) << 24) | (p[1] << 16) | (p[2] << 8) | p[3];
        }
        for(int i = 16; i < 64; ++i)
        {
            const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for(int i = 0; i < 64; ++i)
        {
            const uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            const uint32_t ch = (e & f) ^ (~e & g);
            const uint32_t t1 = hh + S1 + ch + K[i] + w[i];
            const uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const uint32_t t2 = S0 + maj;
            hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }
    std::string out;
    for(int i = 0; i < 8; ++i)
        for(int j = 3; j >= 0; --j)
            out += static_cast<char>((h[i] >> (8 * j)) & 0xff);
    return out;
}

/** @brief HMAC-SHA-256 of `data` with `keyIn` (raw bytes). */
std::string hmacSha256(const std::string& keyIn, const std::string& data)
{
    std::string key = keyIn.size() > 64 ? sha256(keyIn) : keyIn;
    key.resize(64, '\0');
    std::string inner(64, '\0'), outer(64, '\0');
    for(int i = 0; i < 64; ++i)
    {
        inner[i] = static_cast<char>(key[i] ^ 0x36);
        outer[i] = static_cast<char>(key[i] ^ 0x5c);
    }
    return sha256(outer + sha256(inner + data));
}

/**
 * @brief PBKDF2: HMAC applied `iterations` times, the key derivation SCRAM uses
 *        so that the password itself never crosses the network.
 */
std::string pbkdf2Sha256(const std::string& password, const std::string& salt, unsigned iterations)
{
    /* One 32-byte block is all SCRAM-SHA-256 needs. */
    std::string u = hmacSha256(password, salt + std::string("\0\0\0\1", 4));
    std::string result = u;
    for(unsigned i = 1; i < iterations; ++i)
    {
        u = hmacSha256(password, u);
        for(std::size_t j = 0; j < result.size(); ++j)
            result[j] = static_cast<char>(result[j] ^ u[j]);
    }
    return result;
}

// ---- base64 ----------------------------------------------------------------------

/** @brief `data` as base64 with padding. */
std::string base64Encode(const std::string& data)
{
    static const char* table = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    std::size_t i = 0;
    for(; i + 2 < data.size(); i += 3)
    {
        const uint32_t v = (static_cast<unsigned char>(data[i]) << 16) | (static_cast<unsigned char>(data[i + 1]) << 8) |
                           static_cast<unsigned char>(data[i + 2]);
        out += table[(v >> 18) & 63];
        out += table[(v >> 12) & 63];
        out += table[(v >> 6) & 63];
        out += table[v & 63];
    }
    if(i < data.size())
    {
        uint32_t v = static_cast<unsigned char>(data[i]) << 16;
        if(i + 1 < data.size())
            v |= static_cast<unsigned char>(data[i + 1]) << 8;
        out += table[(v >> 18) & 63];
        out += table[(v >> 12) & 63];
        out += i + 1 < data.size() ? table[(v >> 6) & 63] : '=';
        out += '=';
    }
    return out;
}

/**
 * @brief Decode base64 `text`.
 *
 * @return false when it is not base64
 */
bool base64Decode(const std::string& text, std::string& out)
{
    out.clear();
    uint32_t acc = 0;
    int bits = 0;
    for(std::size_t i = 0; i < text.size(); ++i)
    {
        const char c = text[i];
        int v;
        if(c >= 'A' && c <= 'Z') v = c - 'A';
        else if(c >= 'a' && c <= 'z') v = c - 'a' + 26;
        else if(c >= '0' && c <= '9') v = c - '0' + 52;
        else if(c == '+') v = 62;
        else if(c == '/') v = 63;
        else if(c == '=') break;
        else return false;
        acc = (acc << 6) | static_cast<uint32_t>(v);
        bits += 6;
        if(bits >= 8)
        {
            bits -= 8;
            out += static_cast<char>((acc >> bits) & 0xff);
        }
    }
    return true;
}

// ---- misc ------------------------------------------------------------------------

/**
 * @brief Random bytes for the login's nonce: from the operating system
 *        (/dev/urandom) when it has one; otherwise a xorshift generator seeded
 *        from the clock (only on targets without /dev/urandom).
 */
std::string randomBytes(std::size_t count)
{
    std::string out;
    if(FILE* f = std::fopen("/dev/urandom", "rb"))
    {
        out.resize(count);
        const std::size_t n = std::fread(&out[0], 1, count, f);
        std::fclose(f);
        if(n == count)
            return out;
        out.clear();
    }
    static uint64_t state = 0;
    if(state == 0)
        state = static_cast<uint64_t>(std::chrono::high_resolution_clock::now().time_since_epoch().count()) | 1;
    for(std::size_t i = 0; i < count; ++i)
    {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        out += static_cast<char>(state & 0xff);
    }
    return out;
}

/** @brief `bytes` as lower-case hex. */
std::string toHex(const std::string& bytes)
{
    static const char* digits = "0123456789abcdef";
    std::string out;
    for(std::size_t i = 0; i < bytes.size(); ++i)
    {
        out += digits[(static_cast<unsigned char>(bytes[i]) >> 4) & 15];
        out += digits[static_cast<unsigned char>(bytes[i]) & 15];
    }
    return out;
}

} // namespace crypto
} // namespace db
} // namespace paras
