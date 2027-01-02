// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file TlsContextMbed.cpp
 * @brief TlsContext with Mbed TLS 3.6 (PARAS_TLS_BACKEND=mbedtls): the same
 *        SPVA server profile as TlsContext.cpp (OpenSSL), from a PEM identity.
 *
 * Identity (EPICS_PVAS_TLS_KEYCHAIN):
 *   a folder        key.pem (private key), cert.pem (this server's
 *                   certificate, optionally followed by intermediates),
 *                   ca.pem (CA certificates: trust anchors)
 *   a .pem file     the private key and the certificates in one file: the
 *                   first certificate is this server's, the others are CA
 *                   certificates (as a PKCS#12 keychain holds them;
 *                   openssl pkcs12 -in server.p12 -nodes -out server.pem)
 * Files are read through the C library (std::ifstream): from disk on Linux,
 * from the ROM archive linked into the image on the boards (/paras/id).
 * EPICS_PVAS_TLS_KEYCHAIN_PWD_FILE: password of an encrypted PKCS#8 key.
 *
 * No certificate status here (no OCSP in Mbed TLS): see docs/SPVA.md.
 */
#include "../TlsContext.h"

#include <fstream>
#include <sstream>

#include <cstdio>
#include <cstdlib>

#include "mbedtls/ctr_drbg.h"
#include "mbedtls/debug.h"
#include "mbedtls/oid.h"
#include "mbedtls/x509.h"

#include "MbedPlatform.h"
#include "MbedTypes.h"

namespace paras {
namespace spva {

/* ---- MbedContext / MbedSession ------------------------------------------------ */

/** @brief Empty Mbed TLS structures (init only). */
MbedContext::MbedContext()
{
    mbedtls_ssl_config_init(&conf);
    mbedtls_x509_crt_init(&chain);
    mbedtls_x509_crt_init(&trust);
    mbedtls_pk_init(&key);
}

/** @brief Frees the Mbed TLS structures, under mbedLock(). */
MbedContext::~MbedContext()
{
    pva::osal::LockGuard lock(mbedLock());
    mbedtls_ssl_config_free(&conf);
    mbedtls_x509_crt_free(&chain);
    mbedtls_x509_crt_free(&trust);
    mbedtls_pk_free(&key);
}

/** @brief A new session on context `c` (kept alive by the session). */
MbedSession::MbedSession(const std::shared_ptr<MbedContext>& c) : context(c)
{
    mbedtls_ssl_init(&ssl);
}

/** @brief Frees the session, under mbedLock(). */
MbedSession::~MbedSession()
{
    pva::osal::LockGuard lock(mbedLock());
    mbedtls_ssl_free(&ssl);
}

namespace {

/**
 * @brief Spec 3.3 / 3.4 / 3.5 (Mbed TLS has no Ed25519; the rest as OpenSSL).
 */
const int kCipherSuites[] = {
    MBEDTLS_TLS1_3_AES_256_GCM_SHA384,
    MBEDTLS_TLS1_3_CHACHA20_POLY1305_SHA256,
    MBEDTLS_TLS1_3_AES_128_GCM_SHA256,
    0
};
const uint16_t kGroups[] = {
    MBEDTLS_SSL_IANA_TLS_GROUP_X25519,
    MBEDTLS_SSL_IANA_TLS_GROUP_SECP256R1,
    MBEDTLS_SSL_IANA_TLS_GROUP_SECP384R1,
    MBEDTLS_SSL_IANA_TLS_GROUP_NONE
};
const uint16_t kSignatureAlgorithms[] = {
    MBEDTLS_TLS1_3_SIG_ECDSA_SECP256R1_SHA256,
    MBEDTLS_TLS1_3_SIG_ECDSA_SECP384R1_SHA384,
    MBEDTLS_TLS1_3_SIG_RSA_PSS_RSAE_SHA256,
    MBEDTLS_TLS1_3_SIG_RSA_PSS_RSAE_SHA384,
    MBEDTLS_TLS1_3_SIG_RSA_PSS_RSAE_SHA512,
    /* For certificate signatures only (Mbed TLS has one list for both; TLS
     * 1.3 never uses PKCS#1 v1.5 in CertificateVerify): PVACMS signs
     * certificates with sha256WithRSAEncryption, and a peer checks the
     * chain it sends against this list. */
    MBEDTLS_TLS1_3_SIG_RSA_PKCS1_SHA256,
    MBEDTLS_TLS1_3_SIG_RSA_PKCS1_SHA384,
    MBEDTLS_TLS1_3_SIG_RSA_PKCS1_SHA512,
    MBEDTLS_TLS1_3_SIG_NONE
};

/**
 * @brief The whole file at `path` into `data`.
 *
 * @return false when it cannot be opened
 */
bool readFile(const std::string& path, std::string& data)
{
    std::ifstream in(path.c_str(), std::ios::in | std::ios::binary);
    if(!in)
        return false;
    std::ostringstream text;
    text << in.rdbuf();
    data = text.str();
    return true;
}

/** @brief True when `text` ends with `suffix`. */
bool endsWith(const std::string& text, const char* suffix)
{
    const std::string s(suffix);
    return text.size() >= s.size() && text.compare(text.size() - s.size(), s.size(), s) == 0;
}

/**
 * @brief The PEM blocks of one kind ("CERTIFICATE"), each with its own NUL end
 *        as mbedtls_x509_crt_parse() wants it.
 */
std::vector<std::string> pemBlocks(const std::string& text, const char* kind)
{
    std::vector<std::string> blocks;
    const std::string begin = std::string("-----BEGIN ") + kind + "-----";
    const std::string end = std::string("-----END ") + kind + "-----";
    std::size_t at = 0;
    for(;;)
    {
        const std::size_t b = text.find(begin, at);
        if(b == std::string::npos)
            break;
        const std::size_t e = text.find(end, b);
        if(e == std::string::npos)
            break;
        blocks.push_back(text.substr(b, e + end.size() - b));
        at = e + end.size();
    }
    return blocks;
}

/** @brief The private key block, whatever its PEM label. */
std::string keyBlock(const std::string& text)
{
    static const char* const kinds[] = { "PRIVATE KEY", "ENCRYPTED PRIVATE KEY", "EC PRIVATE KEY",
                                         "RSA PRIVATE KEY" };
    for(const char* kind : kinds)
    {
        const std::vector<std::string> b = pemBlocks(text, kind);
        if(!b.empty())
            return b.front();
    }
    return std::string();
}

/**
 * @brief Add the PEM certificates in `pem` to `list`.
 *
 * @return false with `error` naming `where` when one cannot be read
 */
bool parseCertificate(mbedtls_x509_crt* list, const std::string& pem, std::string& error, const std::string& where)
{
    const int rc = mbedtls_x509_crt_parse(list, reinterpret_cast<const unsigned char*>(pem.c_str()),
                                          pem.size() + 1);
    if(rc != 0)
    {
        error = "cannot read a certificate in " + where + ": " + mbedError(rc);
        return false;
    }
    return true;
}

/**
 * @brief True when the certificate issued itself (issuer name equals subject
 *        name).
 */
bool selfIssued(const mbedtls_x509_crt* cert)
{
    return cert->issuer_raw.len == cert->subject_raw.len &&
           std::equal(cert->issuer_raw.p, cert->issuer_raw.p + cert->issuer_raw.len, cert->subject_raw.p);
}

/**
 * @brief Spec 4.2: a client certificate MUST name clientAuth in its extended
 *        key usage (Mbed TLS itself accepts one without the extension).
 */
int verifyClient(void*, mbedtls_x509_crt* cert, int depth, uint32_t* flags)
{
    if(depth == 0 && !mbedHasClientAuth(cert))
        *flags |= MBEDTLS_X509_BADCERT_EXT_KEY_USAGE;
    return 0;
}

#if defined(MBEDTLS_DEBUG_C)
/** @brief Mbed TLS debug output to stderr (when debugging is switched on). */
void debugLine(void*, int level, const char* file, int line, const char* text)
{
    std::fprintf(stderr, "mbedtls[%d] %s:%d: %s", level, file, line, text);
}
#endif

} // namespace

/* ---- TlsContext ----------------------------------------------------------------- */

/** @brief An empty context; create() loads it. */
TlsContext::TlsContext(const TlsServerConfig& config)
    : config_(config),
      ctx_(nullptr),
      cert_(nullptr),
      issuer_(nullptr)
{
}

/**
 * @brief Nothing to free here: the Mbed TLS context goes with the last session
 *        using it.
 */
TlsContext::~TlsContext()
{
    /* mbed_ goes with its last session. */
}

/**
 * @brief No OpenSSL trust store in the Mbed TLS build: null (certificate status
 *        is OpenSSL only).
 */
X509_STORE* TlsContext::trustStore() const
{
    return nullptr;                       // certificate status is OpenSSL only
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
 * @brief mbedTLS build: read the keychain (key, our certificate, intermediates,
 *        trust anchors) and set the TLS 1.3 profile and client-certificate
 *        policy.
 */
bool TlsContext::load(std::string& error)
{
    if(!mbedInit(error))
        return false;

    /* ---- Read the identity ------------------------------------------------- */
    const std::string& path = config_.keychain;
    if(endsWith(path, ".p12") || endsWith(path, ".pfx"))
    {
        error = "keychain " + path + " is PKCS#12, which this build (Mbed TLS) cannot read; "
                "convert it: openssl pkcs12 -in " + path + " -nodes -out server.pem";
        return false;
    }
    std::string keyText, certText, caText;
    std::string where = path;
    if(readFile(path + "/key.pem", keyText))
    {
        where = path + "/";
        if(!readFile(path + "/cert.pem", certText))
        {
            error = "identity folder " + path + " has no cert.pem";
            return false;
        }
        if(!readFile(path + "/ca.pem", caText))
        {
            error = "identity folder " + path + " has no ca.pem (trust anchor)";
            return false;
        }
    }
    else
    {
        std::string all;
        if(!readFile(path, all))
        {
            error = "cannot open keychain " + path;
            return false;
        }
        keyText = keyBlock(all);
        const std::vector<std::string> certs = pemBlocks(all, "CERTIFICATE");
        if(!certs.empty())
            certText = certs.front();
        for(std::size_t i = 1; i < certs.size(); ++i)
            caText += certs[i] + "\n";
    }
    const std::string key = keyBlock(keyText);
    const std::vector<std::string> own = pemBlocks(certText, "CERTIFICATE");
    const std::vector<std::string> authorities = pemBlocks(caText, "CERTIFICATE");
    if(key.empty() || own.empty())
    {
        error = "keychain " + path + " holds no private key and certificate (PEM)";
        return false;
    }
    if(authorities.empty())
    {
        error = "keychain " + path + " holds no CA certificate (trust anchor)";
        return false;
    }
    std::string password;
    if(!config_.passwordFile.empty() && !readPasswordFile(config_.passwordFile, password))
    {
        error = "cannot read the keychain password file " + config_.passwordFile;
        return false;
    }

    /* m before the lock: on an early return it is freed after the lock is
     * released (~MbedContext takes the lock itself). */
    std::shared_ptr<MbedContext> m = std::make_shared<MbedContext>();
    pva::osal::LockGuard lock(mbedLock());

    /* Our certificate, then the intermediates from cert.pem and ca.pem. */
    for(const std::string& pem : own)
        if(!parseCertificate(&m->chain, pem, error, where + "cert.pem"))
            return false;
    for(const std::string& pem : authorities)
    {
        if(!parseCertificate(&m->trust, pem, error, where + "ca.pem"))
            return false;
    }
    for(const mbedtls_x509_crt* a = &m->trust; a != nullptr && a->raw.p != nullptr; a = a->next)
        if(!selfIssued(a))
        {
            const int rc = mbedtls_x509_crt_parse_der(&m->chain, a->raw.p, a->raw.len);
            if(rc != 0)
            {
                error = "cannot add an intermediate CA to the chain: " + mbedError(rc);
                return false;
            }
        }
    int rc = mbedtls_pk_parse_key(&m->key, reinterpret_cast<const unsigned char*>(key.c_str()), key.size() + 1,
                                  password.empty() ? nullptr : reinterpret_cast<const unsigned char*>(password.c_str()),
                                  password.size(), mbedRandom, nullptr);
    if(rc == MBEDTLS_ERR_PK_PASSWORD_REQUIRED || rc == MBEDTLS_ERR_PK_PASSWORD_MISMATCH)
    {
        error = "cannot decrypt keychain " + path + (password.empty()
                ? std::string(": the key is encrypted, set EPICS_PVAS_TLS_KEYCHAIN_PWD_FILE")
                : std::string(": wrong password"));
        return false;
    }
    if(rc != 0)
    {
        error = "cannot read the private key of " + path + ": " + mbedError(rc);
        return false;
    }

    /* ---- Our certificate (spec 4.2) ----------------------------------------- */
    if(!mbedHasServerAuth(&m->chain))
    {
        error = "the keychain certificate is not a server certificate "
                "(serverAuth missing from its extended key usage)";
        return false;
    }
    if(!mbedClockValid())
    {
        error = "the clock is not set (RTC, EPICS_TS_NTP_INET, or timeSet before iocInit; "
                "checked once, when TLS starts): certificate dates cannot be checked";
        return false;
    }
    uint32_t flags = 0;
    rc = mbedtls_x509_crt_verify(&m->chain, &m->trust, nullptr, nullptr, &flags, nullptr, nullptr);
    if(rc != 0)
    {
        char info[256];
        mbedtls_x509_crt_verify_info(info, sizeof(info), "", flags);
        std::string text(info);
        while(!text.empty() && (text.back() == '\n' || text.back() == ' '))
            text.pop_back();
        error = "the server certificate does not verify against the keychain's trust anchors: " + text;
        return false;
    }
    rc = mbedtls_pk_check_pair(&m->chain.pk, &m->key, mbedRandom, nullptr);
    if(rc != 0)
    {
        error = "the keychain key does not match its certificate";
        return false;
    }

    /* ---- Protocol profile (spec section 3) ---------------------------------- */
    rc = mbedtls_ssl_config_defaults(&m->conf, MBEDTLS_SSL_IS_SERVER, MBEDTLS_SSL_TRANSPORT_STREAM,
                                     MBEDTLS_SSL_PRESET_DEFAULT);
    if(rc != 0)
    {
        error = "TLS configuration: " + mbedError(rc);
        return false;
    }
    mbedtls_ssl_conf_rng(&m->conf, mbedRandom, nullptr);
    mbedtls_ssl_conf_min_tls_version(&m->conf, MBEDTLS_SSL_VERSION_TLS1_3);
    mbedtls_ssl_conf_max_tls_version(&m->conf, MBEDTLS_SSL_VERSION_TLS1_3);
    mbedtls_ssl_conf_ciphersuites(&m->conf, kCipherSuites);
    mbedtls_ssl_conf_groups(&m->conf, kGroups);
    mbedtls_ssl_conf_sig_algs(&m->conf, kSignatureAlgorithms);
    mbedtls_ssl_conf_tls13_key_exchange_modes(&m->conf, MBEDTLS_SSL_TLS1_3_KEY_EXCHANGE_MODE_EPHEMERAL);
    rc = mbedtls_ssl_conf_own_cert(&m->conf, &m->chain, &m->key);
    if(rc != 0)
    {
        error = "TLS configuration (own certificate): " + mbedError(rc);
        return false;
    }
    /* ---- Client certificates ------------------------------------------------- */
    mbedtls_ssl_conf_ca_chain(&m->conf, &m->trust, nullptr);
    m->requireClientCert = config_.requireClientCert;
    mbedtls_ssl_conf_authmode(&m->conf, config_.requireClientCert ? MBEDTLS_SSL_VERIFY_REQUIRED
                                                                   : MBEDTLS_SSL_VERIFY_OPTIONAL);
    mbedtls_ssl_conf_verify(&m->conf, verifyClient, nullptr);
#if defined(MBEDTLS_DEBUG_C)
    if(const char* level = std::getenv("PARAS_MBEDTLS_DEBUG"))
    {
        mbedtls_ssl_conf_dbg(&m->conf, debugLine, nullptr);
        mbedtls_debug_set_threshold(std::atoi(level));
    }
#endif

    const MbedCertificateSummary summary = summarizeMbedCertificate(&m->chain);
    identity_ = summary.subject;
    certId_ = summary.certId;
    statusPv_ = summary.statusPv;
    mbed_ = m;
    return true;
}

/**
 * @brief Wrap an accepted TCP connection in a new TLS session (handshake
 *        later).
 */
TlsSocket* TlsContext::wrap(pva::osal::ITcpSocket* accepted)
{
    MbedSession* session = new MbedSession(mbed_);
    int rc;
    {
        pva::osal::LockGuard lock(mbedLock());
        rc = mbedtls_ssl_setup(&session->ssl, &mbed_->conf);
    }
    if(rc != 0)
    {
        delete session;                 // takes the lock itself
        return nullptr;
    }
    return new TlsSocket(accepted, session);
}

} // namespace spva
} // namespace paras
