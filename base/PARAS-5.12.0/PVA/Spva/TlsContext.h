/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file TlsContext.h
 * @brief The server's TLS identity and policy, set up once from the keychain
 *        and shared by every TLS connection:
 *
 *   - TLS 1.3 only, the SPVA cipher suites, groups and signature algorithms
 *     (spec 3.1-3.5); no session tickets or resumption (3.7), no early data
 *     (3.8); SNI ignored (3.6)
 *   - this server's key and certificate chain from a PKCS#12 keychain; its
 *     CA certificates are the trust anchors for client certificates (4.6)
 *   - client certificates verified strictly (RFC 5280 path validation, the
 *     required key identifiers and key usages, clientAuth in the extended key
 *     usage, OpenSSL security level 2 for key sizes: 4.2, 4.8)
 *
 * Two implementations of this class, chosen at build time
 * (PARAS_TLS_BACKEND): TlsContext.cpp with OpenSSL (Linux; PKCS#12 keychain,
 * certificate status) and Tls/TlsContextMbed.cpp with Mbed TLS 3.6 (every
 * OS, the boards; PEM identity, no certificate status). The layout below is
 * the same for both: OpenSSL uses ctx_/cert_/issuer_, Mbed TLS uses mbed_.
 */
#ifndef PARAS_SPVA_TLS_CONTEXT_H_
#define PARAS_SPVA_TLS_CONTEXT_H_

#include <memory>
#include <string>

#include "OSAL/OSALSocket.h"
#include "PeerCredentials.h"
#include "SpvaConfig.h"
#include "TlsSocket.h"

typedef struct ssl_ctx_st SSL_CTX;
typedef struct x509_st X509;
typedef struct x509_store_st X509_STORE;

namespace paras { namespace spva { struct MbedContext; } }

namespace paras {
namespace spva {


/**
 * @brief The server side of Secure PVA: the keychain (key, certificate, CAs)
 *        loaded into a TLS 1.3 context, from which each accepted connection
 *        gets its TLS session (wrap()).
 */
class TlsContext
{
public:
    /** @brief Null (with `error` set) when the keychain cannot be used. */
    static TlsContext* create(const TlsServerConfig& config, std::string& error);
    ~TlsContext();

    /**
     * @brief A TLS socket over an accepted connection (handshake not done yet);
     *        takes ownership of `accepted`.
     *
     * Null only if OpenSSL is out of memory, and then `accepted` is still the
     * caller's.
     */
    TlsSocket* wrap(pva::osal::ITcpSocket* accepted);

    /** @brief The settings the context was made with. */
    const TlsServerConfig& config() const { return config_; }

    /**
     * @brief This server's certificate subject and certificate ID, for logs.
     */
    const std::string& identity() const { return identity_; }
    /**
     * @brief This server's certificate ID (issuer key id and serial), for logs
     *        and status.
     */
    const std::string& certId() const { return certId_; }

    /**
     * @brief For the certificate-status monitor: this server's certificate, its
     *        issuer, its status PV (empty: none), and the trust anchors.
     *
     * Valid while the context exists.
     */
    X509* certificate() const { return cert_; }
    /** @brief The certificate that issued this server's certificate. */
    X509* issuer() const { return issuer_; }
    /**
     * @brief This server's certificate-status PV (empty: the certificate has
     *        none).
     */
    const std::string& statusPv() const { return statusPv_; }
    X509_STORE* trustStore() const;

private:
    explicit TlsContext(const TlsServerConfig& config);
    TlsContext(const TlsContext&) = delete;
    TlsContext& operator=(const TlsContext&) = delete;

    bool load(std::string& error);

    TlsServerConfig config_;
    SSL_CTX* ctx_;
    std::string identity_;
    std::string certId_;
    std::string statusPv_;
    X509* cert_;
    X509* issuer_;
    /**
     * @brief Mbed TLS backend: configuration, keys and trust anchors, shared
     *        with every session (a session may outlive this object).
     */
    std::shared_ptr<MbedContext> mbed_;
};

/**
 * @brief The client side (PARAS client library, OpenSSL only): the same TLS 1.3
 *        profile, used to connect to SPVA servers.
 *
 *   - trust anchors: the CA certificates of the client's keychain
 *     (EPICS_PVA_TLS_KEYCHAIN); a server certificate must chain to one, be
 *     current, and have serverAuth in its extended key usage (spec 4.2, 4.6).
 *     No host name check: SPVA identifies servers by certificate, not by
 *     DNS name, and sends no SNI (3.6).
 *   - own certificate: when the keychain holds a key and a certificate with
 *     clientAuth, it is presented and the client authenticates as "x509";
 *     a keychain with CA certificates only gives server-authenticated TLS
 *     (the client is then "ca" or "anonymous" over TLS, if the server
 *     allows it: client_cert=optional).
 */
class TlsClientContext
{
public:
    /** @brief Null (with `error` set) when the keychain cannot be used. */
    static TlsClientContext* create(const std::string& keychain, const std::string& passwordFile,
                                    std::string& error);
    ~TlsClientContext();

    /**
     * @brief A client TLS socket over a connected socket (handshake not done
     *        yet: TlsSocket::connectHandshake); takes ownership of `connected`.
     *
     * Null only if OpenSSL is out of memory, and then `connected` is still the
     * caller's.
     */
    TlsSocket* wrap(pva::osal::ITcpSocket* connected);

    /** @brief A certificate to present: x509 authentication is possible. */
    bool hasCertificate() const { return cert_ != nullptr; }
    /**
     * @brief Its subject ("CN=operator1, O=TIFR, OU=LINAC"); empty without one.
     */
    const std::string& identity() const { return identity_; }
    /**
     * @brief Trust anchors (for the server certificate's status,
     *        CertStatusMonitor).
     */
    X509_STORE* trustStore() const;

private:
    TlsClientContext();
    TlsClientContext(const TlsClientContext&) = delete;
    TlsClientContext& operator=(const TlsClientContext&) = delete;

    bool load(const std::string& keychain, const std::string& passwordFile, std::string& error);

    SSL_CTX* ctx_;
    X509* cert_;
    std::string identity_;
};

} // namespace spva
} // namespace paras

#endif /* PARAS_SPVA_TLS_CONTEXT_H_ */
