/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file X509Info.h
 * @brief What SPVA reads from an X.509 certificate (spec sections 4.3, 4.4,
 *        7.1): the subject fields, the certificate status PV (SPvaCertStatusURI
 *        extension) and the certificate ID \<issuer-skid>:\<serial>.
 */
#ifndef PARAS_SPVA_X509_INFO_H_
#define PARAS_SPVA_X509_INFO_H_

#include <string>

typedef struct x509_st X509;

namespace paras {
namespace spva {

/**
 * @brief OID of the SPvaCertStatusURI extension (IA5String holding a PV name).
 */
constexpr const char* kCertStatusUriOid = "1.3.6.1.4.1.37427.1";

/**
 * @brief What PARAS takes from a certificate: its names, subject, status PV and
 *        certificate ID.
 */
struct CertificateSummary
{
    std::string commonName;        ///< CN
    std::string organization;      ///< O
    std::string organizationUnit;  ///< OU, several joined with ";"
    std::string subject;           ///< "CN=\<x>, O=\<y>[, OU=\<z>]"
    std::string statusPv;          ///< SPvaCertStatusURI, empty if absent
    std::string certId;            ///< \<issuer-skid 8 hex>:\<serial 20 digits>
};

/**
 * @brief `issuer`: the certificate that signed `cert` (for the issuer SKID in
 *        the certificate ID); may be null (certId then uses the authority key
 *        ID of `cert`, or is empty).
 */
CertificateSummary summarizeCertificate(X509* cert, X509* issuer);

/** @brief Common name of a certificate ("" when it has none). */
std::string commonName(X509* cert);

} // namespace spva
} // namespace paras

#endif /* PARAS_SPVA_X509_INFO_H_ */
