// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file TlsSocket.cpp
 * @brief TLS 1.3 session over an OSAL TCP socket with memory BIOs (see
 *        TlsSocket.h).
 */
#include "TlsSocket.h"
#include "X509Info.h"

#include <cerrno>
#include <climits>
#include <cstdio>

#include <openssl/bio.h>
#include <openssl/err.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>

#include "OSAL/OSALTime.h"

namespace paras {
namespace spva {

namespace {

/**
 * @brief Bytes moved between the network and OpenSSL per step: one TLS record.
 */
constexpr std::size_t kChunk = 16384;

/**
 * @brief Largest plaintext given to SSL_write at once, so a big monitor update
 *        (NTNDArray) is encrypted and sent piece by piece instead of being held
 *        twice in memory.
 */
constexpr std::size_t kWriteChunk = 65536;

/** @brief The reason for the last OpenSSL failure, as text. */
std::string openSslError()
{
    const unsigned long code = ERR_peek_last_error();
    if(code == 0)
        return std::string();
    char text[256];
    ERR_error_string_n(code, text, sizeof(text));
    return text;
}

/**
 * @brief Why a client certificate was not accepted.
 *
 * OpenSSL's own text for the extended key usage case differs between versions
 * ("unsupported ..." in 1.1.1, "unsuitable ..." in 3.x), so that case has a
 * fixed reason.
 */
std::string verifyFailure(long verify, bool client)
{
    if(verify == X509_V_ERR_INVALID_PURPOSE)
        return client ? "not a server certificate (serverAuth missing from its extended key usage)"
                      : "not a client certificate (clientAuth missing from its extended key usage)";
    return X509_verify_cert_error_string(verify);
}

} // namespace

/**
 * @brief A TLS session over a TCP socket.
 *
 * OpenSSL works on two memory BIOs (bytes in, bytes out); this class moves them
 * to and from the socket itself, so the same socket timeouts apply as without
 * TLS.
 */
TlsSocket::TlsSocket(pva::osal::ITcpSocket* inner, SSL* ssl, Role role)
    : inner_(inner),
      ssl_(ssl),
      in_(BIO_new(BIO_s_mem())),
      out_(BIO_new(BIO_s_mem())),
      mutex_(pva::osal::createMutex()),
      broken_(false),
      established_(false)
{
    /* An empty input buffer means "wait for more", not end of stream. */
    BIO_set_mem_eof_return(in_, -1);
    SSL_set_bio(ssl_, in_, out_);        // ssl_ now owns both BIOs
    role_ = role;
    if(role == Role::Client)
        SSL_set_connect_state(ssl_);
    else
        SSL_set_accept_state(ssl_);
    credentials_.isTLS = true;
}

/** @brief Frees the TLS session, the wrapped socket and the mutex. */
TlsSocket::~TlsSocket()
{
    SSL_free(ssl_);
    delete inner_;
    delete mutex_;
}

std::string TlsSocket::sessionDescription() const
{
    std::string text = SSL_get_version(ssl_);
    if(const char* cipher = SSL_get_cipher_name(ssl_))
        text += std::string(" ") + cipher;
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

/** @brief Send everything OpenSSL has queued in the outgoing BIO. */
bool TlsSocket::flushLocked()
{
    uint8_t buffer[kChunk];
    while(BIO_ctrl_pending(out_) > 0)
    {
        const int count = BIO_read(out_, buffer, sizeof(buffer));
        if(count <= 0)
            break;
        int sent = 0;
        while(sent < count)
        {
            const int n = inner_->send(buffer + sent, static_cast<std::size_t>(count - sent));
            if(n <= 0)
                return false;
            sent += n;
        }
    }
    return true;
}

void TlsSocket::feed(const uint8_t* raw, int count)
{
    pva::osal::LockGuard lock(*mutex_);
    BIO_write(in_, raw, count);
}

/** @brief Decrypt what is buffered: data, "need more bytes", or closed. */
TlsSocket::ReadResult TlsSocket::readLocked(uint8_t* data, std::size_t size, int& count)
{
    ERR_clear_error();
    const int n = SSL_read(ssl_, data, static_cast<int>(size > INT_MAX ? INT_MAX : size));
    const int reason = n > 0 ? SSL_ERROR_NONE : SSL_get_error(ssl_, n);
    /* Reading can make OpenSSL answer (TLS 1.3 key update): send it. */
    if(!flushLocked())
        markBroken();
    if(n > 0)
    {
        count = n;
        return ReadResult::Data;
    }
    if(reason == SSL_ERROR_WANT_READ)
        return ReadResult::NeedInput;
    if(reason == SSL_ERROR_ZERO_RETURN)
        return ReadResult::Closed;               // close_notify from the peer
    return ReadResult::Failed;
}

bool TlsSocket::acceptHandshake(int timeoutMs, std::string& error)
{
    if(role_ != Role::Server)
    {
        error = "acceptHandshake on a client socket";
        return false;
    }
    return handshake(timeoutMs, error);
}

bool TlsSocket::connectHandshake(int timeoutMs, std::string& error)
{
    if(role_ != Role::Client)
    {
        error = "connectHandshake on a server socket";
        return false;
    }
    return handshake(timeoutMs, error);
}

/**
 * @brief The handshake (client or server) within timeoutMs.
 *
 * A failed verification ends with a TLS alert; a plain PVA peer (first byte
 * 0xCA, not a TLS record 0x16) is reported as such rather than as a TLS error.
 */
bool TlsSocket::handshake(int timeoutMs, std::string& error)
{
    const bool client = role_ == Role::Client;
    const uint64_t deadline = pva::osal::monotonicMilliseconds() +
                              static_cast<uint64_t>(timeoutMs > 0 ? timeoutMs : 0);
    uint8_t raw[kChunk];
    bool firstBytes = true;

    for(;;)
    {
        int rc;
        int reason;
        {
            pva::osal::LockGuard lock(*mutex_);
            ERR_clear_error();
            rc = SSL_do_handshake(ssl_);
            reason = rc == 1 ? SSL_ERROR_NONE : SSL_get_error(ssl_, rc);
            if(rc != 1 && reason != SSL_ERROR_WANT_READ)
            {
                error = openSslError();
                const long verify = SSL_get_verify_result(ssl_);
                if(verify != X509_V_OK)
                    error += std::string(error.empty() ? "" : "; ") +
                             (client ? "server certificate: " : "client certificate: ") +
                             verifyFailure(verify, client);
                if(error.empty())
                    error = "TLS handshake failed";
            }
            /* Handshake messages, or the alert that reports the failure
             * (spec 5.1: a failed validation aborts with a TLS alert). */
            const bool sent = flushLocked();
            if(rc == 1 && !sent)
            {
                error = "could not send the end of the TLS handshake";
                return false;
            }
        }

        if(rc == 1)
            break;
        if(reason != SSL_ERROR_WANT_READ)
            return false;

        const uint64_t now = pva::osal::monotonicMilliseconds();
        if(now >= deadline)
        {
            error = client ? "no TLS handshake from the server in time"
                           : "no TLS handshake from the client in time";
            return false;
        }
        const int n = inner_->receiveFor(raw, sizeof(raw), static_cast<int>(deadline - now));
        if(n < 0)
        {
            error = client ? "server closed the connection during the TLS handshake"
                           : "client closed the connection during the TLS handshake";
            return false;
        }
        if(n > 0)
        {
            /* A plain PVA peer starts with its own header (0xCA) instead of
             * a TLS record (0x16): say so instead of a TLS error. */
            if(firstBytes && raw[0] == 0xCA)
            {
                error = client ? "a plain PVA server on that port (not TLS)"
                               : "plain PVA client on the TLS port";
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
    if(!credentials_.hasCertificate)
        return nullptr;
#if OPENSSL_VERSION_NUMBER >= 0x30000000L
    return SSL_get0_peer_certificate(ssl_);
#else
    X509* cert = SSL_get_peer_certificate(ssl_);
    X509_free(cert);                     // the session keeps its reference
    return cert;
#endif
}

/**
 * @brief The certificate that issued the client's verified certificate (from
 *        the verified chain), or null.
 */
X509* TlsSocket::peerIssuer() const
{
    if(!credentials_.hasCertificate)
        return nullptr;
    STACK_OF(X509)* chain = SSL_get0_verified_chain(ssl_);
    return chain != nullptr && sk_X509_num(chain) > 1 ? sk_X509_value(chain, 1) : nullptr;
}

/**
 * @brief After the handshake: the peer's certificate and its issuing chain
 *        become the connection's credentials for the access rules.
 */
void TlsSocket::readCertificate()
{
    credentials_.isTLS = true;
    credentials_.hasCertificate = false;

#if OPENSSL_VERSION_NUMBER >= 0x30000000L
    X509* leaf = SSL_get0_peer_certificate(ssl_);
#else
    X509* leaf = SSL_get_peer_certificate(ssl_);
    if(leaf != nullptr)
        X509_free(leaf);                         // ssl_ still holds a reference
#endif
    if(leaf == nullptr || SSL_get_verify_result(ssl_) != X509_V_OK)
        return;

    STACK_OF(X509)* chain = SSL_get0_verified_chain(ssl_);
    X509* issuer = chain != nullptr && sk_X509_num(chain) > 1 ? sk_X509_value(chain, 1) : nullptr;
    const CertificateSummary summary = summarizeCertificate(leaf, issuer);

    credentials_.hasCertificate = true;
    credentials_.subject = summary.subject;
    credentials_.organization = summary.organization;
    credentials_.organizationUnit = summary.organizationUnit;
    credentials_.certId = summary.certId;
    credentials_.statusPv = summary.statusPv;
    credentials_.account = summary.commonName;

    /* Authority: the issuing CA up to the root (spec 11.1). */
    credentials_.authority.clear();
    for(int i = 1; chain != nullptr && i < sk_X509_num(chain); ++i)
        credentials_.authority.push_back(commonName(sk_X509_value(chain, i)));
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
        ERR_clear_error();
        const int n = SSL_write(ssl_, data + done, static_cast<int>(piece));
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
 * @brief Return decrypted bytes, waiting for the network outside the lock with
 *        the wrapped socket's receive timeout (its errno, EAGAIN on timeout, is
 *        kept).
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

        /* Wait for the network outside the lock, with the receive timeout of
         * the wrapped socket. Its errno (EAGAIN on timeout) is returned
         * unchanged. */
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
            return n;                            // 0: nothing yet, -1: closed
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
 * @brief End the session: a TLS close_notify when it is still healthy (best
 *        effort), then close the TCP socket.
 */
void TlsSocket::close()
{
    if(established_ && !broken_)
    {
        /* Best effort close_notify; the peer may already be gone. */
        pva::osal::LockGuard lock(*mutex_);
        ERR_clear_error();
        SSL_shutdown(ssl_);
        flushLocked();
    }
    markBroken();
    inner_->close();
}

} // namespace spva
} // namespace paras
