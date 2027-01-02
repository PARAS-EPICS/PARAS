// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file X509Info.cpp
 * @brief Reading the SPVA identity fields from a certificate (see X509Info.h).
 */
#include "X509Info.h"

#include <cstdio>
#include <vector>

#include <openssl/asn1.h>
#include <openssl/bn.h>
#include <openssl/objects.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>

namespace paras {
namespace spva {

namespace {

/** @brief An ASN.1 string as UTF-8 text (empty when absent). */
std::string asn1Text(const ASN1_STRING* value)
{
    if(value == nullptr)
        return std::string();
    unsigned char* utf8 = nullptr;
    const int length = ASN1_STRING_to_UTF8(&utf8, value);
    if(length < 0 || utf8 == nullptr)
        return std::string();
    std::string text(reinterpret_cast<const char*>(utf8), static_cast<std::size_t>(length));
    OPENSSL_free(utf8);
    return text;
}

/**
 * @brief Every value of one attribute (CN, O, OU) in the order of the subject's
 *        string form (last RDN first, as "CN=..., O=..." prints).
 */
std::vector<std::string> nameValues(X509_NAME* name, int nid)
{
    std::vector<std::string> values;
    if(name == nullptr)
        return values;
    for(int i = X509_NAME_entry_count(name) - 1; i >= 0; --i)
    {
        X509_NAME_ENTRY* entry = X509_NAME_get_entry(name, i);
        if(OBJ_obj2nid(X509_NAME_ENTRY_get_object(entry)) == nid)
            values.push_back(asn1Text(X509_NAME_ENTRY_get_data(entry)));
    }
    return values;
}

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
std::string hex(const unsigned char* data, int length)
{
    static const char digits[] = "0123456789abcdef";
    std::string text;
    for(int i = 0; i < length; ++i)
    {
        text.push_back(digits[data[i] >> 4]);
        text.push_back(digits[data[i] & 0x0F]);
    }
    return text;
}

/**
 * @brief SPvaCertStatusURI: an IA5String inside the extension's OCTET STRING.
 */
std::string statusPvOf(X509* cert)
{
    ASN1_OBJECT* oid = OBJ_txt2obj(kCertStatusUriOid, 1);
    if(oid == nullptr)
        return std::string();
    const int index = X509_get_ext_by_OBJ(cert, oid, -1);
    ASN1_OBJECT_free(oid);
    if(index < 0)
        return std::string();

    ASN1_OCTET_STRING* data = X509_EXTENSION_get_data(X509_get_ext(cert, index));
    if(data == nullptr)
        return std::string();
    const unsigned char* p = ASN1_STRING_get0_data(data);
    ASN1_IA5STRING* text = d2i_ASN1_IA5STRING(nullptr, &p, ASN1_STRING_length(data));
    if(text == nullptr)
        /* Not DER: take the bytes as they are (still names the PV). */
        return std::string(reinterpret_cast<const char*>(ASN1_STRING_get0_data(data)),
                           static_cast<std::size_t>(ASN1_STRING_length(data)));
    std::string pv(reinterpret_cast<const char*>(ASN1_STRING_get0_data(text)),
                   static_cast<std::size_t>(ASN1_STRING_length(text)));
    ASN1_IA5STRING_free(text);
    return pv;
}

/**
 * @brief Serial in decimal, left-padded with zeroes to 20 digits (section 7.1).
 */
std::string serialText(X509* cert)
{
    BIGNUM* number = ASN1_INTEGER_to_BN(X509_get0_serialNumber(cert), nullptr);
    if(number == nullptr)
        return std::string();
    char* decimal = BN_bn2dec(number);
    BN_free(number);
    if(decimal == nullptr)
        return std::string();
    std::string text(decimal);
    OPENSSL_free(decimal);
    if(text.size() < 20)
        text.insert(0, 20 - text.size(), '0');
    return text;
}

/**
 * @brief The key id of the certificate's issuer: the issuer's subject key id,
 *        or without the issuer the certificate's authority key id (decoded by
 *        hand so OpenSSL 1.1.1 works too).
 */
std::string issuerKeyId(X509* cert, X509* issuer)
{
    if(issuer != nullptr)
    {
        const ASN1_OCTET_STRING* id = X509_get0_subject_key_id(issuer);
        if(id != nullptr)
            return hex(ASN1_STRING_get0_data(id), ASN1_STRING_length(id)).substr(0, 8);
    }
    /* No issuer at hand: the authority key ID of the certificate itself.
     * Decoded from the extension, which works with OpenSSL 1.1.1 (CentOS 8,
     * RHEL 8) as well as 3.x (X509_get0_authority_key_id is 3.0 only). */
    AUTHORITY_KEYID* akid = static_cast<AUTHORITY_KEYID*>(
        X509_get_ext_d2i(cert, NID_authority_key_identifier, nullptr, nullptr));
    if(akid == nullptr)
        return std::string();
    std::string text;
    if(akid->keyid != nullptr)
        text = hex(ASN1_STRING_get0_data(akid->keyid), ASN1_STRING_length(akid->keyid)).substr(0, 8);
    AUTHORITY_KEYID_free(akid);
    return text;
}

} // namespace

std::string commonName(X509* cert)
{
    if(cert == nullptr)
        return std::string();
    const std::vector<std::string> cn = nameValues(X509_get_subject_name(cert), NID_commonName);
    return cn.empty() ? std::string() : cn.front();
}

/**
 * @brief What the server needs from a certificate: subject, issuer, serial and
 *        the name of its status PV (CERT:STATUS:\<issuer>:\<serial>), used for
 *        the peer's credentials and our own identity.
 */
CertificateSummary summarizeCertificate(X509* cert, X509* issuer)
{
    CertificateSummary summary;
    if(cert == nullptr)
        return summary;

    X509_NAME* subject = X509_get_subject_name(cert);
    const std::vector<std::string> cn = nameValues(subject, NID_commonName);
    const std::vector<std::string> o = nameValues(subject, NID_organizationName);
    const std::vector<std::string> ou = nameValues(subject, NID_organizationalUnitName);

    summary.commonName = cn.empty() ? std::string() : cn.front();
    summary.organization = join(o, ";");
    summary.organizationUnit = join(ou, ";");

    summary.subject = "CN=" + summary.commonName;
    if(!o.empty())
        summary.subject += ", O=" + join(o, ", O=");
    if(!ou.empty())
        summary.subject += ", OU=" + join(ou, ", OU=");

    summary.statusPv = statusPvOf(cert);

    const std::string skid = issuerKeyId(cert, issuer);
    const std::string serial = serialText(cert);
    if(!skid.empty() && !serial.empty())
        summary.certId = skid + ":" + serial;
    return summary;
}

} // namespace spva
} // namespace paras
