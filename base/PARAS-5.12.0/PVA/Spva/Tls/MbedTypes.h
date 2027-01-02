/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file MbedTypes.h
 * @brief Internal to the Mbed TLS backend: the shared server configuration (one
 *        per TlsContext, kept alive by every session that uses it), the
 *        per-connection session, and reading the SPVA identity fields from a
 *        certificate.
 */
#ifndef PARAS_SPVA_MBED_TYPES_H_
#define PARAS_SPVA_MBED_TYPES_H_

#include <memory>
#include <string>
#include <vector>

#include "mbedtls/pk.h"
#include "mbedtls/ssl.h"
#include "mbedtls/x509_crt.h"

#include "../PeerCredentials.h"
#include "../SpvaConfig.h"

namespace paras {
namespace spva {

/**
 * @brief The Mbed TLS side of a TlsContext: the TLS configuration, our
 *        certificate chain, the trust anchors and the private key.
 */
struct MbedContext
{
    mbedtls_ssl_config conf;
    mbedtls_x509_crt chain;      ///< our certificate, then the intermediates we send
    mbedtls_x509_crt trust;      ///< trust anchors for client certificates
    mbedtls_pk_context key;
    bool requireClientCert = true;

    MbedContext();
    ~MbedContext();
    MbedContext(const MbedContext&) = delete;
    MbedContext& operator=(const MbedContext&) = delete;
};

/**
 * @brief The Mbed TLS side of one TLS session, with an in-memory transport:
 *        received bytes are queued in `in`, produced bytes collected in `out`,
 *        as OpenSSL's memory BIOs.
 */
struct MbedSession
{
    std::shared_ptr<MbedContext> context;
    mbedtls_ssl_context ssl;
    /** @brief Memory transport, as OpenSSL's memory BIOs: */
    std::string in;      ///< received from the network, not yet read by Mbed TLS
    std::size_t inPos = 0;
    std::string out;     ///< produced by Mbed TLS, not yet sent

    explicit MbedSession(const std::shared_ptr<MbedContext>& c);
    ~MbedSession();
    MbedSession(const MbedSession&) = delete;
    MbedSession& operator=(const MbedSession&) = delete;
};

/**
 * @brief SPVA identity fields of a certificate (as X509Info.h for OpenSSL).
 */
struct MbedCertificateSummary
{
    std::string commonName;
    std::string organization;        ///< ";" between several values
    std::string organizationUnit;
    std::string subject;             ///< "CN=.., O=.., OU=.."
    std::string statusPv;            ///< SPvaCertStatusURI extension, empty if none
    std::string certId;              ///< \<issuer SKID first 8 hex>:\<serial, 20 digits>
};
MbedCertificateSummary summarizeMbedCertificate(const mbedtls_x509_crt* cert);
std::string mbedCommonName(const mbedtls_x509_name* name);

/**
 * @brief Extended key usage present and containing serverAuth / clientAuth.
 */
bool mbedHasServerAuth(const mbedtls_x509_crt* cert);
bool mbedHasClientAuth(const mbedtls_x509_crt* cert);

} // namespace spva
} // namespace paras

#endif /* PARAS_SPVA_MBED_TYPES_H_ */
