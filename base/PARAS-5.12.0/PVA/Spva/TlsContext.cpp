// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file TlsContext.cpp
 * @brief Server TLS setup from a PKCS#12 keychain (see TlsContext.h).
 */
#include "TlsContext.h"
#include "X509Info.h"

#include <openssl/bio.h>
#include <openssl/err.h>
#include <openssl/pkcs12.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>

namespace paras {
namespace spva {

namespace {

/** @brief Spec 3.3, strongest first. */
const char* const kCipherSuites =
    "TLS_AES_256_GCM_SHA384:TLS_CHACHA20_POLY1305_SHA256:TLS_AES_128_GCM_SHA256";
/** @brief Spec 3.4. */
const char* const kGroups = "X25519:P-256:P-384";
/** @brief Spec 3.5: what we accept in CertificateVerify (no PKCS#1 v1.5). */
const char* const kSignatureAlgorithms =
    "ecdsa_secp256r1_sha256:ecdsa_secp384r1_sha384:ed25519:"
    "rsa_pss_rsae_sha256:rsa_pss_rsae_sha384:rsa_pss_rsae_sha512";

/**
 * @brief `what`, then the last OpenSSL error if any; the error queue is
 *        cleared.
 */
std::string lastError(const char* what)
{
    const unsigned long code = ERR_peek_last_error();
    std::string text = what;
    if(code != 0)
    {
        char reason[256];
        ERR_error_string_n(code, reason, sizeof(reason));
        text += std::string(": ") + reason;
    }
    ERR_clear_error();
    return text;
}

/** @brief True when the certificate issued itself (a root CA). */
bool selfIssued(X509* cert)
{
    return X509_check_issued(cert, cert) == X509_V_OK;
}

/**
 * @brief Spec 4.2: an entity certificate MUST list its role in the extended key
 *        usage.
 *
 * OpenSSL's purpose check alone accepts a certificate with no extended key
 * usage at all.
 */
bool hasExtendedKeyUsage(X509* cert, uint32_t usage)
{
    return (X509_get_extension_flags(cert) & EXFLAG_XKUSAGE) != 0 &&
           (X509_get_extended_key_usage(cert) & usage) != 0;
}

/**
 * @brief OpenSSL verify callback on the server: the client's own certificate
 *        must also allow client authentication (extended key usage clientAuth).
 */
int verifyClient(int ok, X509_STORE_CTX* store)
{
    if(ok == 1 && X509_STORE_CTX_get_error_depth(store) == 0 &&
       !hasExtendedKeyUsage(X509_STORE_CTX_get_current_cert(store), XKU_SSL_CLIENT))
    {
        X509_STORE_CTX_set_error(store, X509_V_ERR_INVALID_PURPOSE);
        return 0;
    }
    return ok;
}

/**
 * @brief OpenSSL verify callback on the client: the server's certificate must
 *        also allow server authentication (extended key usage serverAuth).
 */
int verifyServer(int ok, X509_STORE_CTX* store)
{
    if(ok == 1 && X509_STORE_CTX_get_error_depth(store) == 0 &&
       !hasExtendedKeyUsage(X509_STORE_CTX_get_current_cert(store), XKU_SSL_SERVER))
    {
        X509_STORE_CTX_set_error(store, X509_V_ERR_INVALID_PURPOSE);
        return 0;
    }
    return ok;
}

/** @brief The TLS 1.3 profile of spec section 3, for either side. */
bool applyProfile(SSL_CTX* ctx)
{
    if(SSL_CTX_set_min_proto_version(ctx, TLS1_3_VERSION) != 1 ||
       SSL_CTX_set_max_proto_version(ctx, TLS1_3_VERSION) != 1 ||
       SSL_CTX_set_ciphersuites(ctx, kCipherSuites) != 1 ||
       SSL_CTX_set1_groups_list(ctx, kGroups) != 1 ||
       SSL_CTX_set1_sigalgs_list(ctx, kSignatureAlgorithms) != 1)
        return false;
    SSL_CTX_set_security_level(ctx, 2);     // RSA >= 2048, EC >= 224 bits
    SSL_CTX_set_session_cache_mode(ctx, SSL_SESS_CACHE_OFF);
    return true;
}

/**
 * @brief What a PKCS#12 keychain holds: the private key, the certificate and
 *        the CA certificates that came with it.
 */
struct Keychain
{
    EVP_PKEY* key = nullptr;
    X509* cert = nullptr;
    STACK_OF(X509)* authorities = nullptr;

    /** @brief Frees the key and the certificates. */
    ~Keychain()
    {
        EVP_PKEY_free(key);
        X509_free(cert);
        sk_X509_pop_free(authorities, X509_free);
    }
};

/**
 * @brief `needIdentity`: the keychain must hold a key and its certificate (a
 *        server); a client may use CA certificates alone.
 */
bool readKeychain(const std::string& path, const std::string& passwordFile, bool needIdentity,
                  Keychain& keychain, std::string& error)
{
    std::string password;
    if(!passwordFile.empty() && !readPasswordFile(passwordFile, password))
    {
        error = "cannot read the keychain password file " + passwordFile;
        return false;
    }

    BIO* file = BIO_new_file(path.c_str(), "rb");
    if(file == nullptr)
    {
        error = "cannot open keychain " + path;
        ERR_clear_error();
        return false;
    }
    PKCS12* p12 = d2i_PKCS12_bio(file, nullptr);
    BIO_free(file);
    if(p12 == nullptr)
    {
        error = lastError(("keychain " + path + " is not a PKCS#12 file").c_str());
        return false;
    }
    /* An empty password tries both "no password" and "" (OpenSSL). */
    const int ok = PKCS12_parse(p12, password.c_str(), &keychain.key, &keychain.cert,
                                &keychain.authorities);
    PKCS12_free(p12);
    if(ok != 1)
    {
        error = lastError(("cannot decrypt keychain " + path +
                           " (wrong password, or a legacy PKCS#12 cipher)").c_str());
        return false;
    }
    if(needIdentity && (keychain.key == nullptr || keychain.cert == nullptr))
    {
        error = "keychain " + path +
                " holds no private key and certificate (a trust-only file cannot identify a server)";
        return false;
    }
    if((keychain.key == nullptr) != (keychain.cert == nullptr))
    {
        error = "keychain " + path + " holds a key without its certificate, or the reverse";
        return false;
    }
    if(keychain.authorities == nullptr || sk_X509_num(keychain.authorities) == 0)
    {
        error = "keychain " + path + " holds no CA certificate (trust anchor)";
        return false;
    }
    return true;
}

} // namespace

/** @brief An empty context; create() loads it. */
TlsContext::TlsContext(const TlsServerConfig& config)
    : config_(config),
      ctx_(nullptr),
      cert_(nullptr),
      issuer_(nullptr)
{
}

/**
 * @brief Frees the certificates and the OpenSSL context.
 *
 * Sessions made with it hold their own references.
 */
TlsContext::~TlsContext()
{
    X509_free(cert_);
    X509_free(issuer_);
    SSL_CTX_free(ctx_);
}

/**
 * @brief The trust anchors of the OpenSSL context (the keychain's CA
 *        certificates), or null before loading.
 */
X509_STORE* TlsContext::trustStore() const
{
    return ctx_ != nullptr ? SSL_CTX_get_cert_store(ctx_) : nullptr;
}

TlsContext* TlsContext::create(const TlsServerConfig& config, std::string& error)
{
    TlsContext* context = new TlsContext(config);
    if(!context->load(error))
    {
        delete context;
        return nullptr;
    }
    return context;
}

/**
 * @brief OpenSSL build: read the keychain (key, our certificate, intermediates,
 *        trust anchors) and set the profile: TLS 1.3, no session tickets, no
 *        early data, client-certificate policy from the options.
 */
bool TlsContext::load(std::string& error)
{
    Keychain keychain;
    if(!readKeychain(config_.keychain, config_.passwordFile, true, keychain, error))
        return false;

    ctx_ = SSL_CTX_new(TLS_server_method());
    if(ctx_ == nullptr)
    {
        error = lastError("SSL_CTX_new");
        return false;
    }

    /* ---- Protocol profile (spec section 3) ---------------------------- */
    if(!applyProfile(ctx_))
    {
        error = lastError("TLS 1.3 profile not available in this OpenSSL");
        return false;
    }
    SSL_CTX_set_options(ctx_, SSL_OP_NO_TICKET | SSL_OP_CIPHER_SERVER_PREFERENCE |
                              SSL_OP_NO_RENEGOTIATION);
    SSL_CTX_set_num_tickets(ctx_, 0);        // no NewSessionTicket (3.7)
    SSL_CTX_set_max_early_data(ctx_, 0);     // no 0-RTT (3.8)

    /* ---- Trust anchors and our chain (4.6) ----------------------------- */
    X509_STORE* store = SSL_CTX_get_cert_store(ctx_);
    STACK_OF(X509)* intermediates = sk_X509_new_null();
    for(int i = 0; i < sk_X509_num(keychain.authorities); ++i)
    {
        X509* authority = sk_X509_value(keychain.authorities, i);
        X509_STORE_add_cert(store, authority);
        if(!selfIssued(authority))
        {
            SSL_CTX_add1_chain_cert(ctx_, authority);
            sk_X509_push(intermediates, authority);
        }
    }
    ERR_clear_error();     // X509_STORE_add_cert reports duplicates as errors

    /* ---- Our certificate (4.2) ------------------------------------------ */
    if(!hasExtendedKeyUsage(keychain.cert, XKU_SSL_SERVER))
    {
        sk_X509_free(intermediates);
        error = "the keychain certificate is not a server certificate "
                "(serverAuth missing from its extended key usage)";
        return false;
    }

    X509_STORE_CTX* check = X509_STORE_CTX_new();
    X509_STORE_CTX_init(check, store, keychain.cert, intermediates);
    X509_STORE_CTX_set_purpose(check, X509_PURPOSE_SSL_SERVER);
    X509_VERIFY_PARAM_set_flags(X509_STORE_CTX_get0_param(check), X509_V_FLAG_X509_STRICT);
    const bool verified = X509_verify_cert(check) == 1;
    STACK_OF(X509)* chain = X509_STORE_CTX_get0_chain(check);
    X509* issuer = verified && chain != nullptr && sk_X509_num(chain) > 1 ? sk_X509_value(chain, 1) : nullptr;
    const CertificateSummary own = summarizeCertificate(keychain.cert, issuer);
    if(issuer != nullptr)
    {
        X509_up_ref(issuer);
        issuer_ = issuer;
    }
    const int verifyError = X509_STORE_CTX_get_error(check);
    X509_STORE_CTX_free(check);
    sk_X509_free(intermediates);
    if(!verified)
    {
        error = std::string("the server certificate does not verify against the keychain's "
                            "trust anchors: ") + X509_verify_cert_error_string(verifyError);
        ERR_clear_error();
        return false;
    }

    if(SSL_CTX_use_certificate(ctx_, keychain.cert) != 1 ||
       SSL_CTX_use_PrivateKey(ctx_, keychain.key) != 1 ||
       SSL_CTX_check_private_key(ctx_) != 1)
    {
        error = lastError("the keychain key does not match its certificate");
        return false;
    }

    identity_ = own.subject;
    certId_ = own.certId;
    statusPv_ = own.statusPv;
    X509_up_ref(keychain.cert);
    cert_ = keychain.cert;

    /* ---- Client certificates ---------------------------------------------- */
    SSL_CTX_set_verify(ctx_, SSL_VERIFY_PEER |
                       (config_.requireClientCert ? SSL_VERIFY_FAIL_IF_NO_PEER_CERT : 0),
                       verifyClient);
    SSL_CTX_set_purpose(ctx_, X509_PURPOSE_SSL_CLIENT);
    X509_VERIFY_PARAM_set_flags(SSL_CTX_get0_param(ctx_), X509_V_FLAG_X509_STRICT);
    return true;
}

TlsSocket* TlsContext::wrap(pva::osal::ITcpSocket* accepted)
{
    SSL* ssl = SSL_new(ctx_);
    if(ssl == nullptr)
    {
        ERR_clear_error();
        return nullptr;
    }
    return new TlsSocket(accepted, ssl);
}

// ===========================================================================
// Client side
// ===========================================================================

/** @brief An empty client context; create() loads it. */
TlsClientContext::TlsClientContext()
    : ctx_(nullptr),
      cert_(nullptr)
{
}

/** @brief Frees the certificate and the OpenSSL context. */
TlsClientContext::~TlsClientContext()
{
    X509_free(cert_);
    SSL_CTX_free(ctx_);
}

X509_STORE* TlsClientContext::trustStore() const
{
    return ctx_ != nullptr ? SSL_CTX_get_cert_store(ctx_) : nullptr;
}

TlsClientContext* TlsClientContext::create(const std::string& keychain, const std::string& passwordFile,
                                           std::string& error)
{
    TlsClientContext* context = new TlsClientContext();
    if(!context->load(keychain, passwordFile, error))
    {
        delete context;
        return nullptr;
    }
    return context;
}

/**
 * @brief The client side: trust anchors from the keychain, and our certificate
 *        only if it verifies against them (a server would check the same).
 *
 * No session resumption or early data.
 */
bool TlsClientContext::load(const std::string& path, const std::string& passwordFile, std::string& error)
{
    Keychain keychain;
    if(!readKeychain(path, passwordFile, false, keychain, error))
        return false;

    ctx_ = SSL_CTX_new(TLS_client_method());
    if(ctx_ == nullptr)
    {
        error = lastError("SSL_CTX_new");
        return false;
    }
    if(!applyProfile(ctx_))
    {
        error = lastError("TLS 1.3 profile not available in this OpenSSL");
        return false;
    }
    /* No session resumption, no early data (3.7, 3.8): a client that never
     * offers a ticket gets none to use. */
    SSL_CTX_set_options(ctx_, SSL_OP_NO_TICKET | SSL_OP_NO_RENEGOTIATION);

    X509_STORE* store = SSL_CTX_get_cert_store(ctx_);
    STACK_OF(X509)* intermediates = sk_X509_new_null();
    for(int i = 0; i < sk_X509_num(keychain.authorities); ++i)
    {
        X509* authority = sk_X509_value(keychain.authorities, i);
        X509_STORE_add_cert(store, authority);
        if(!selfIssued(authority))
        {
            SSL_CTX_add1_chain_cert(ctx_, authority);
            sk_X509_push(intermediates, authority);
        }
    }
    ERR_clear_error();

    if(keychain.cert != nullptr)
    {
        /* Our certificate: a client certificate that verifies against our own
         * trust anchors (a server checks the same, 4.2, 4.6). */
        if(!hasExtendedKeyUsage(keychain.cert, XKU_SSL_CLIENT))
        {
            sk_X509_free(intermediates);
            error = "the keychain certificate is not a client certificate "
                    "(clientAuth missing from its extended key usage)";
            return false;
        }
        X509_STORE_CTX* check = X509_STORE_CTX_new();
        X509_STORE_CTX_init(check, store, keychain.cert, intermediates);
        X509_STORE_CTX_set_purpose(check, X509_PURPOSE_SSL_CLIENT);
        X509_VERIFY_PARAM_set_flags(X509_STORE_CTX_get0_param(check), X509_V_FLAG_X509_STRICT);
        const bool verified = X509_verify_cert(check) == 1;
        const int verifyError = X509_STORE_CTX_get_error(check);
        X509_STORE_CTX_free(check);
        if(!verified)
        {
            sk_X509_free(intermediates);
            error = std::string("the client certificate does not verify against the keychain's "
                                "trust anchors: ") + X509_verify_cert_error_string(verifyError);
            ERR_clear_error();
            return false;
        }
        if(SSL_CTX_use_certificate(ctx_, keychain.cert) != 1 ||
           SSL_CTX_use_PrivateKey(ctx_, keychain.key) != 1 ||
           SSL_CTX_check_private_key(ctx_) != 1)
        {
            sk_X509_free(intermediates);
            error = lastError("the keychain key does not match its certificate");
            return false;
        }
        identity_ = summarizeCertificate(keychain.cert, nullptr).subject;
        X509_up_ref(keychain.cert);
        cert_ = keychain.cert;
    }
    sk_X509_free(intermediates);

    /* The server's certificate: always verified, serverAuth required. */
    SSL_CTX_set_verify(ctx_, SSL_VERIFY_PEER, verifyServer);
    SSL_CTX_set_purpose(ctx_, X509_PURPOSE_SSL_SERVER);
    X509_VERIFY_PARAM_set_flags(SSL_CTX_get0_param(ctx_), X509_V_FLAG_X509_STRICT);
    return true;
}

TlsSocket* TlsClientContext::wrap(pva::osal::ITcpSocket* connected)
{
    SSL* ssl = SSL_new(ctx_);
    if(ssl == nullptr)
    {
        ERR_clear_error();
        return nullptr;
    }
    return new TlsSocket(connected, ssl, TlsSocket::Role::Client);
}

} // namespace spva
} // namespace paras
