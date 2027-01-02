// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file TlsSocketMbed.cpp
 * @brief TlsSocket with Mbed TLS 3.6 (PARAS_TLS_BACKEND=mbedtls): the same
 *        memory-transport design as TlsSocket.cpp.
 *
 * Mbed TLS reads and writes two byte buffers in MbedSession; this class moves
 * bytes between them and the wrapped OSAL socket, waiting for the network
 * outside every lock.
 *
 * Locks: mutex_ (this session, as with OpenSSL), then mbedLock() (all of
 * Mbed TLS; it is built without its own threading). Always in that order.
 */
#include "../TlsSocket.h"

#include <cerrno>
#include <cstring>

#include "mbedtls/ssl.h"
#include "mbedtls/x509_crt.h"

#include "MbedPlatform.h"
#include "MbedTypes.h"
#include "OSAL/OSALTime.h"

namespace paras {
namespace spva {

namespace {

constexpr std::size_t kChunk = 16384;
constexpr std::size_t kWriteChunk = 16384;    ///< Mbed TLS writes one record at a time

/* ---- Memory transport ---------------------------------------------------------- */

/**
 * @brief Mbed TLS send callback: the encrypted bytes are collected in the
 *        session's `out` buffer, sent later by flushLocked().
 */
int sendToBuffer(void* context, const unsigned char* data, std::size_t size)
{
    MbedSession* session = static_cast<MbedSession*>(context);
    session->out.append(reinterpret_cast<const char*>(data), size);
    return static_cast<int>(size);
}

/**
 * @brief mbedTLS read callback: hand over bytes already received from the
 *        network.
 */
int receiveFromBuffer(void* context, unsigned char* data, std::size_t size)
{
    MbedSession* session = static_cast<MbedSession*>(context);
    const std::size_t available = session->in.size() - session->inPos;
    if(available == 0)
        return MBEDTLS_ERR_SSL_WANT_READ;
    const std::size_t n = available < size ? available : size;
    std::memcpy(data, session->in.data() + session->inPos, n);
    session->inPos += n;
    if(session->inPos == session->in.size())
    {
        session->in.clear();
        session->inPos = 0;
    }
    return static_cast<int>(n);
}

/** @brief True when two raw distinguished names are the same bytes. */
bool sameName(const mbedtls_x509_buf& a, const mbedtls_x509_buf& b)
{
    return a.len == b.len && std::memcmp(a.p, b.p, a.len) == 0;
}

/**
 * @brief The certificate that issued `cert`: from what the client sent, else
 *        from our trust anchors; null if none.
 */
const mbedtls_x509_crt* issuerOf(const mbedtls_x509_crt* cert, const mbedtls_x509_crt* sent,
                                 const mbedtls_x509_crt* trust)
{
    const mbedtls_x509_crt* const lists[] = { sent, trust };
    for(const mbedtls_x509_crt* list : lists)
        for(const mbedtls_x509_crt* c = list; c != nullptr && c->raw.p != nullptr; c = c->next)
            if(c != cert && sameName(cert->issuer_raw, c->subject_raw))
                return c;
    return nullptr;
}

/**
 * @brief Mbed TLS certificate verification flags as readable text for the log.
 */
std::string verifyText(uint32_t flags)
{
    if(flags & MBEDTLS_X509_BADCERT_EXT_KEY_USAGE)
        return "not a client certificate (clientAuth missing from its extended key usage)";
    char info[256];
    mbedtls_x509_crt_verify_info(info, sizeof(info), "", flags);
    std::string text(info);
    while(!text.empty() && (text.back() == '\n' || text.back() == ' '))
        text.pop_back();
    for(std::size_t at; (at = text.find('\n')) != std::string::npos;)
        text.replace(at, 1, "; ");
    return text;
}

} // namespace

TlsSocket::TlsSocket(pva::osal::ITcpSocket* inner, SSL* ssl, Role)
    : inner_(inner),
      ssl_(ssl),
      in_(nullptr),
      out_(nullptr),
      mutex_(pva::osal::createMutex()),
      broken_(false),
      established_(false)
{
    /* Not used with Mbed TLS (TlsContext::wrap makes MbedSession sockets). */
    credentials_.isTLS = true;
}

TlsSocket::TlsSocket(pva::osal::ITcpSocket* inner, MbedSession* session)
    : inner_(inner),
      ssl_(nullptr),
      in_(nullptr),
      out_(nullptr),
      mutex_(pva::osal::createMutex()),
      broken_(false),
      established_(false),
      mbed_(session)
{
    pva::osal::LockGuard lock(mbedLock());
    mbedtls_ssl_set_bio(&mbed_->ssl, mbed_, sendToBuffer, receiveFromBuffer, nullptr);
    credentials_.isTLS = true;
}

/** @brief Frees the Mbed TLS session, the wrapped socket and the mutex. */
TlsSocket::~TlsSocket()
{
    delete mbed_;
    delete inner_;
    delete mutex_;
}

std::string TlsSocket::sessionDescription() const
{
    if(mbed_ == nullptr)
        return "TLS";
    pva::osal::LockGuard lock(mbedLock());
    std::string text = mbedtls_ssl_get_version(&mbed_->ssl);
    if(const char* suite = mbedtls_ssl_get_ciphersuite(&mbed_->ssl))
        text += std::string(" ") + suite;
    return text;
}

/**
 * @brief The stream is unusable (a send or receive failed): every later call
 *        fails at once.
 */
void TlsSocket::markBroken()
{
    broken_ = true;
}

/** @brief Under mutex_ (not mbedLock): send what Mbed TLS produced. */
bool TlsSocket::flushLocked()
{
    std::string pending;
    {
        pva::osal::LockGuard lock(mbedLock());
        pending.swap(mbed_->out);
    }
    std::size_t sent = 0;
    while(sent < pending.size())
    {
        const int n = inner_->send(reinterpret_cast<const uint8_t*>(pending.data()) + sent, pending.size() - sent);
        if(n <= 0)
            return false;
        sent += static_cast<std::size_t>(n);
    }
    return true;
}

void TlsSocket::feed(const uint8_t* raw, int count)
{
    pva::osal::LockGuard lock(*mutex_);
    pva::osal::LockGuard mlock(mbedLock());
    mbed_->in.append(reinterpret_cast<const char*>(raw), static_cast<std::size_t>(count));
}

/** @brief Decrypt what is buffered: data, "need more bytes", or closed. */
TlsSocket::ReadResult TlsSocket::readLocked(uint8_t* data, std::size_t size, int& count)
{
    int n;
    {
        pva::osal::LockGuard lock(mbedLock());
        n = mbedtls_ssl_read(&mbed_->ssl, data, size);
    }
    if(!flushLocked())
        markBroken();
    if(n > 0)
    {
        count = n;
        return ReadResult::Data;
    }
    if(n == MBEDTLS_ERR_SSL_WANT_READ || n == MBEDTLS_ERR_SSL_WANT_WRITE)
        return ReadResult::NeedInput;
    if(n == 0 || n == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY)
        return ReadResult::Closed;
    return ReadResult::Failed;
}

/**
 * @brief The Mbed TLS build is server only (paras_mbedtls_config.h has no TLS
 *        client): the PARAS client speaks Secure PVA with OpenSSL, on Linux.
 */
bool TlsSocket::connectHandshake(int, std::string& error)
{
    error = "Secure PVA client needs the OpenSSL build (PARAS_TLS_BACKEND=openssl)";
    return false;
}

/**
 * @brief Server side of the handshake, within timeoutMs.
 *
 * With an optional client certificate, a certificate that was sent must still
 * verify (as the OpenSSL build does with SSL_VERIFY_PEER).
 */
bool TlsSocket::acceptHandshake(int timeoutMs, std::string& error)
{
    const uint64_t deadline = pva::osal::monotonicMilliseconds() +
                              static_cast<uint64_t>(timeoutMs > 0 ? timeoutMs : 0);
    uint8_t raw[kChunk];
    bool firstBytes = true;

    for(;;)
    {
        int rc;
        {
            pva::osal::LockGuard lock(*mutex_);
            uint32_t flags = 0;
            {
                pva::osal::LockGuard mlock(mbedLock());
                rc = mbedtls_ssl_handshake(&mbed_->ssl);
                if(rc != 0 && rc != MBEDTLS_ERR_SSL_WANT_READ && rc != MBEDTLS_ERR_SSL_WANT_WRITE)
                    flags = mbedtls_ssl_get_verify_result(&mbed_->ssl);
                /* Optional client certificate: a certificate that was sent
                 * must still verify (as OpenSSL with SSL_VERIFY_PEER). */
                if(rc == 0 && mbedtls_ssl_get_peer_cert(&mbed_->ssl) != nullptr)
                {
                    const uint32_t result = mbedtls_ssl_get_verify_result(&mbed_->ssl);
                    if(result != 0)
                    {
                        mbedtls_ssl_send_alert_message(&mbed_->ssl, MBEDTLS_SSL_ALERT_LEVEL_FATAL,
                                                       MBEDTLS_SSL_ALERT_MSG_BAD_CERT);
                        flags = result;
                        rc = MBEDTLS_ERR_X509_CERT_VERIFY_FAILED;
                    }
                }
            }
            if(rc != 0 && rc != MBEDTLS_ERR_SSL_WANT_READ && rc != MBEDTLS_ERR_SSL_WANT_WRITE)
            {
                error = mbedError(rc);
                /* The same words as the OpenSSL build for the common cases. */
                if(rc == MBEDTLS_ERR_SSL_NO_CLIENT_CERTIFICATE)
                {
                    error = "peer did not return a certificate (a client certificate is required)";
                    flags = 0;
                }
                else if(rc == MBEDTLS_ERR_SSL_BAD_PROTOCOL_VERSION)
                    error = "unsupported protocol (TLS 1.3 only)";
                if(flags != 0 && flags != static_cast<uint32_t>(-1))
                    error += "; client certificate: " + verifyText(flags);
            }
            const bool sent = flushLocked();
            if(rc == 0 && !sent)
            {
                error = "could not send the end of the TLS handshake";
                return false;
            }
        }

        if(rc == 0)
            break;
        if(rc != MBEDTLS_ERR_SSL_WANT_READ && rc != MBEDTLS_ERR_SSL_WANT_WRITE)
            return false;

        const uint64_t now = pva::osal::monotonicMilliseconds();
        if(now >= deadline)
        {
            error = "no TLS handshake from the client in time";
            return false;
        }
        const int n = inner_->receiveFor(raw, sizeof(raw), static_cast<int>(deadline - now));
        if(n < 0)
        {
            error = "client closed the connection during the TLS handshake";
            return false;
        }
        if(n > 0)
        {
            if(firstBytes && raw[0] == 0xCA)
            {
                error = "plain PVA client on the TLS port";
                return false;
            }
            firstBytes = false;
            feed(raw, n);
        }
    }

    established_ = true;
    readCertificate();
    return true;
}

X509* TlsSocket::peerCertificate() const
{
    return nullptr;          // OpenSSL objects, for certificate status only
}

/**
 * @brief No issuer certificate in the Mbed TLS build (certificate status is
 *        OpenSSL only): null.
 */
X509* TlsSocket::peerIssuer() const
{
    return nullptr;
}

/**
 * @brief After the handshake: the peer's certificate, if any, becomes the
 *        connection's credentials (subject, issuer, serial) for the access
 *        rules.
 */
void TlsSocket::readCertificate()
{
    credentials_.isTLS = true;
    credentials_.hasCertificate = false;
    pva::osal::LockGuard lock(mbedLock());
    const mbedtls_x509_crt* leaf = mbedtls_ssl_get_peer_cert(&mbed_->ssl);
    if(leaf == nullptr || mbedtls_ssl_get_verify_result(&mbed_->ssl) != 0)
        return;
    const MbedCertificateSummary summary = summarizeMbedCertificate(leaf);
    credentials_.hasCertificate = true;
    credentials_.subject = summary.subject;
    credentials_.organization = summary.organization;
    credentials_.organizationUnit = summary.organizationUnit;
    credentials_.certId = summary.certId;
    credentials_.statusPv = summary.statusPv;
    credentials_.account = summary.commonName;

    /* Authority: the issuing CA up to the root (spec 11.1), from what the
     * client sent and our trust anchors (the chain the handshake verified). */
    credentials_.authority.clear();
    const mbedtls_x509_crt* c = leaf;
    for(int depth = 0; depth < 8; ++depth)
    {
        if(sameName(c->issuer_raw, c->subject_raw))
            break;
        const mbedtls_x509_crt* issuer = issuerOf(c, leaf->next, &mbed_->context->trust);
        if(issuer == nullptr)
            break;
        credentials_.authority.push_back(mbedCommonName(&issuer->subject));
        c = issuer;
    }
}

/** @brief Encrypt and send all of it, or fail. */
int TlsSocket::send(const uint8_t* data, std::size_t size)
{
    if(size == 0)
        return 0;
    pva::osal::LockGuard lock(*mutex_);
    if(broken_ || !established_)
    {
        errno = EPIPE;
        return -1;
    }
    std::size_t done = 0;
    while(done < size)
    {
        const std::size_t piece = size - done < kWriteChunk ? size - done : kWriteChunk;
        int n;
        {
            pva::osal::LockGuard mlock(mbedLock());
            n = mbedtls_ssl_write(&mbed_->ssl, data + done, piece);
        }
        if(n <= 0 || !flushLocked())
        {
            markBroken();
            errno = EPIPE;
            return -1;
        }
        done += static_cast<std::size_t>(n);
    }
    return static_cast<int>(done);
}

/**
 * @brief Return decrypted bytes, reading from the network as needed with the
 *        wrapped socket's receive timeout.
 */
int TlsSocket::receive(uint8_t* data, std::size_t size)
{
    uint8_t raw[kChunk];
    for(;;)
    {
        int count = 0;
        ReadResult result;
        {
            pva::osal::LockGuard lock(*mutex_);
            if(!established_)
            {
                errno = ENOTCONN;
                return -1;
            }
            result = readLocked(data, size, count);
        }
        if(result == ReadResult::Data)
            return count;
        if(result == ReadResult::Closed)
            return 0;
        if(result == ReadResult::Failed)
        {
            markBroken();
            errno = ECONNRESET;
            return -1;
        }
        const int n = inner_->receive(raw, sizeof(raw));
        if(n <= 0)
            return n;
        feed(raw, n);
    }
}

/**
 * @brief The same with its own timeout: 0 if nothing arrived, -1 if closed.
 */
int TlsSocket::receiveFor(uint8_t* data, std::size_t size, int timeoutMs)
{
    if(data == nullptr || size == 0)
        return -1;
    const uint64_t deadline = pva::osal::monotonicMilliseconds() +
                              static_cast<uint64_t>(timeoutMs > 0 ? timeoutMs : 0);
    uint8_t raw[kChunk];
    for(;;)
    {
        int count = 0;
        ReadResult result;
        {
            pva::osal::LockGuard lock(*mutex_);
            if(!established_)
                return -1;
            result = readLocked(data, size, count);
        }
        if(result == ReadResult::Data)
            return count;
        if(result != ReadResult::NeedInput)
        {
            markBroken();
            return -1;
        }
        const uint64_t now = pva::osal::monotonicMilliseconds();
        const int left = now >= deadline ? 0 : static_cast<int>(deadline - now);
        const int n = inner_->receiveFor(raw, sizeof(raw), left);
        if(n <= 0)
            return n;
        feed(raw, n);
    }
}

/**
 * @brief Receive timeout of the wrapped TCP socket (a TLS read waits for
 *        network data through it).
 */
void TlsSocket::setReceiveTimeoutSeconds(int seconds)
{
    inner_->setReceiveTimeoutSeconds(seconds);
}

/** @brief Send timeout of the wrapped TCP socket. */
void TlsSocket::setSendTimeoutMilliseconds(int milliseconds)
{
    inner_->setSendTimeoutMilliseconds(milliseconds);
}

/** @brief The peer's address, from the wrapped TCP socket. */
bool TlsSocket::peerAddress(char* text, std::size_t size) const
{
    return inner_->peerAddress(text, size);
}

/**
 * @brief Stop the connection from any task: the stream is marked broken and the
 *        TCP socket shut down, so a blocked receive returns.
 */
void TlsSocket::shutdown()
{
    markBroken();
    inner_->shutdown();
}

/**
 * @brief End the session: a TLS close_notify when it is still healthy, then
 *        close the TCP socket.
 */
void TlsSocket::close()
{
    if(established_ && !broken_)
    {
        pva::osal::LockGuard lock(*mutex_);
        {
            pva::osal::LockGuard mlock(mbedLock());
            mbedtls_ssl_close_notify(&mbed_->ssl);
        }
        flushLocked();
    }
    markBroken();
    inner_->close();
}

} // namespace spva
} // namespace paras
