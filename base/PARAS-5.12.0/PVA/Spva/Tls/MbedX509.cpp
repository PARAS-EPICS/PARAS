// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file MbedX509.cpp
 * @brief SPVA identity fields from a certificate with Mbed TLS (see
 *        MbedTypes.h); the same text as X509Info.cpp gives with OpenSSL, so
 *        logs and peer credentials read alike on Linux and on the boards.
 */
#include "MbedTypes.h"

#include <algorithm>

#include "mbedtls/asn1.h"
#include "mbedtls/bignum.h"
#include "mbedtls/oid.h"

namespace paras {
namespace spva {

namespace {

/** @brief SPvaCertStatusURI, 1.3.6.1.4.1.37427.1, DER content bytes. */
const unsigned char kStatusUriOid[] = { 0x2B, 0x06, 0x01, 0x04, 0x01, 0x82, 0xA4, 0x33, 0x01 };

/** @brief True when `oid` is the DER-encoded OID `der` of `size` bytes. */
bool oidIs(const mbedtls_asn1_buf& oid, const char* der, std::size_t size)
{
    return oid.len == size && std::equal(oid.p, oid.p + size, reinterpret_cast<const unsigned char*>(der));
}

/**
 * @brief Every value of one attribute, in the order OpenSSL prints the subject
 *        (last RDN first).
 */
std::vector<std::string> nameValues(const mbedtls_x509_name* name, const char* oid, std::size_t oidSize)
{
    std::vector<std::string> values;
    for(const mbedtls_x509_name* n = name; n != nullptr; n = n->next)
        if(oidIs(n->oid, oid, oidSize))
            values.push_back(std::string(reinterpret_cast<const char*>(n->val.p), n->val.len));
    std::reverse(values.begin(), values.end());
    return values;
}

#define NAME_VALUES(name, OID) nameValues((name), OID, sizeof(OID) - 1)

/** @brief The values joined with `separator`. */
std::string join(const std::vector<std::string>& values, const char* separator)
{
    std::string text;
    for(std::size_t i = 0; i < values.size(); ++i)
    {
        if(i != 0)
            text += separator;
        text += values[i];
    }
    return text;
}

/** @brief Bytes as lower-case hexadecimal. */
std::string hex(const unsigned char* data, std::size_t size)
{
    static const char digits[] = "0123456789abcdef";
    std::string text;
    for(std::size_t i = 0; i < size; ++i)
    {
        text.push_back(digits[data[i] >> 4]);
        text.push_back(digits[data[i] & 0x0F]);
    }
    return text;
}

/**
 * @brief The extension's IA5String, found by walking the raw v3 extensions:
 *   Extensions ::= SEQUENCE OF Extension
 *   Extension  ::= SEQUENCE { extnID OID, critical BOOLEAN DEFAULT FALSE, extnValue OCTET STRING }
 */
std::string statusPvOf(const mbedtls_x509_crt* cert)
{
    unsigned char* p = cert->v3_ext.p;
    if(p == nullptr || cert->v3_ext.len == 0)
        return std::string();
    const unsigned char* end = p + cert->v3_ext.len;
    std::size_t len = 0;
    /* v3_ext covers the [3] EXPLICIT wrapper's content: SEQUENCE OF Extension. */
    if(mbedtls_asn1_get_tag(&p, end, &len, MBEDTLS_ASN1_CONSTRUCTED | MBEDTLS_ASN1_SEQUENCE) != 0)
        return std::string();
    const unsigned char* extsEnd = p + len;
    while(p < extsEnd)
    {
        if(mbedtls_asn1_get_tag(&p, extsEnd, &len, MBEDTLS_ASN1_CONSTRUCTED | MBEDTLS_ASN1_SEQUENCE) != 0)
            return std::string();
        const unsigned char* extEnd = p + len;
        std::size_t oidLen = 0;
        if(mbedtls_asn1_get_tag(&p, extEnd, &oidLen, MBEDTLS_ASN1_OID) != 0)
            return std::string();
        const bool match = oidLen == sizeof(kStatusUriOid) && std::equal(p, p + oidLen, kStatusUriOid);
        p += oidLen;
        if(match)
        {
            int critical = 0;
            mbedtls_asn1_get_bool(&p, extEnd, &critical);      // optional
            std::size_t octets = 0;
            if(mbedtls_asn1_get_tag(&p, extEnd, &octets, MBEDTLS_ASN1_OCTET_STRING) != 0)
                return std::string();
            unsigned char* q = p;
            std::size_t textLen = 0;
            if(mbedtls_asn1_get_tag(&q, p + octets, &textLen, MBEDTLS_ASN1_IA5_STRING) == 0)
                return std::string(reinterpret_cast<const char*>(q), textLen);
            /* Not DER: the bytes as they are (still names the PV). */
            return std::string(reinterpret_cast<const char*>(p), octets);
        }
        p = const_cast<unsigned char*>(extEnd);
    }
    return std::string();
}

/**
 * @brief Serial in decimal, left-padded with zeroes to 20 digits (spec 7.1).
 */
std::string serialText(const mbedtls_x509_crt* cert)
{
    mbedtls_mpi n;
    mbedtls_mpi_init(&n);
    std::string text;
    if(mbedtls_mpi_read_binary(&n, cert->serial.p, cert->serial.len) == 0)
    {
        char buffer[256];       // Mbed TLS asks for bits/2 + 3 (a 160-bit serial: 83)
        std::size_t written = 0;
        if(mbedtls_mpi_write_string(&n, 10, buffer, sizeof(buffer), &written) == 0)
            text = buffer;
    }
    mbedtls_mpi_free(&n);
    if(!text.empty() && text.size() < 20)
        text.insert(0, 20 - text.size(), '0');
    return text;
}

} // namespace

/** @brief The first CN of a name, or empty. */
std::string mbedCommonName(const mbedtls_x509_name* name)
{
    const std::vector<std::string> cn = NAME_VALUES(name, MBEDTLS_OID_AT_CN);
    return cn.empty() ? std::string() : cn.front();
}

/**
 * @brief What the server needs from a certificate: subject, issuer and serial,
 *        used for the peer's credentials and our own identity.
 */
MbedCertificateSummary summarizeMbedCertificate(const mbedtls_x509_crt* cert)
{
    MbedCertificateSummary summary;
    if(cert == nullptr)
        return summary;
    const std::vector<std::string> cn = NAME_VALUES(&cert->subject, MBEDTLS_OID_AT_CN);
    const std::vector<std::string> o = NAME_VALUES(&cert->subject, MBEDTLS_OID_AT_ORGANIZATION);
    const std::vector<std::string> ou = NAME_VALUES(&cert->subject, MBEDTLS_OID_AT_ORG_UNIT);
    summary.commonName = cn.empty() ? std::string() : cn.front();
    summary.organization = join(o, ";");
    summary.organizationUnit = join(ou, ";");
    summary.subject = "CN=" + summary.commonName;
    if(!o.empty())
        summary.subject += ", O=" + join(o, ", O=");
    if(!ou.empty())
        summary.subject += ", OU=" + join(ou, ", OU=");
    summary.statusPv = statusPvOf(cert);
    /* The issuer's key ID = this certificate's authority key ID (the same
     * value OpenSSL takes from the issuer's subject key ID). */
    const mbedtls_x509_buf& akid = cert->authority_key_id.keyIdentifier;
    const std::string skid = akid.p != nullptr ? hex(akid.p, akid.len).substr(0, 8) : std::string();
    const std::string serial = serialText(cert);
    if(!skid.empty() && !serial.empty())
        summary.certId = skid + ":" + serial;
    return summary;
}

/**
 * @brief True when the certificate has an extended key usage extension that
 *        includes `oid`.
 */
static bool hasUsage(const mbedtls_x509_crt* cert, const char* oid, std::size_t size)
{
    return mbedtls_x509_crt_has_ext_type(cert, MBEDTLS_X509_EXT_EXTENDED_KEY_USAGE) &&
           mbedtls_x509_crt_check_extended_key_usage(cert, oid, size) == 0;
}

bool mbedHasServerAuth(const mbedtls_x509_crt* cert)
{
    return hasUsage(cert, MBEDTLS_OID_SERVER_AUTH, MBEDTLS_OID_SIZE(MBEDTLS_OID_SERVER_AUTH));
}

/**
 * @brief True when the certificate allows client authentication (extended key
 *        usage clientAuth).
 */
bool mbedHasClientAuth(const mbedtls_x509_crt* cert)
{
    return hasUsage(cert, MBEDTLS_OID_CLIENT_AUTH, MBEDTLS_OID_SIZE(MBEDTLS_OID_CLIENT_AUTH));
}

} // namespace spva
} // namespace paras
