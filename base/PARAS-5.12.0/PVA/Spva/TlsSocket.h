/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file TlsSocket.h
 * @brief TLS 1.3 over an already connected OSAL TCP socket, offered to the PVA
 *        code as an ordinary pva::osal::ITcpSocket.
 *
 * PVAConnection reads and writes PVA frames through it exactly as through a
 * plain socket; the PVA byte stream inside the TLS records is unchanged (SPVA
 * spec section 2.1).
 *
 * How it works
 *   OpenSSL never touches the network itself. It reads and writes two memory
 *   buffers (BIOs); this class moves bytes between them and the wrapped
 *   socket with the OSAL calls only (send, receive, receiveFor):
 *
 *     PVAConnection --send()--> SSL_write --> out BIO --> inner->send()
 *     PVAConnection <-receive()- SSL_read  <-- in BIO <-- inner->receive()
 *
 *   PVAConnection uses one socket from two threads: the receive thread and
 *   the monitor sender. A TLS session is one state machine, so every OpenSSL
 *   call is made under one mutex. Waiting for network data happens outside
 *   that mutex, so a receive that is waiting never holds up a monitor send.
 *
 * Semantics kept from the plain socket (PVAConnection relies on them)
 *   receive() > 0  bytes (decrypted PVA stream)
 *             = 0  the peer ended the session (close_notify or TCP close)
 *             < 0  error; errno EAGAIN/EWOULDBLOCK when the receive timeout
 *                  set with setReceiveTimeoutSeconds() expired with nothing
 *                  new (the idle/echo logic depends on this)
 *   shutdown() may be called from another thread; close() only by the owner.
 *
 * Ownership: the TlsSocket owns the wrapped socket and the SSL object.
 */
#ifndef PARAS_SPVA_TLS_SOCKET_H_
#define PARAS_SPVA_TLS_SOCKET_H_

#include <stdint.h>
#include <string>

#include "OSAL/OSALAtomic.h"
#include "OSAL/OSALMutex.h"
#include "OSAL/OSALSocket.h"
#include "PeerCredentials.h"

typedef struct ssl_st SSL;
typedef struct bio_st BIO;
typedef struct x509_st X509;

namespace paras {
namespace spva {

struct MbedSession;

/**
 * @brief A TLS connection that looks like a plain TCP socket (ITcpSocket), so
 *        PVAConnection runs unchanged over TLS.
 *
 * It wraps an accepted (or connected) TCP socket; acceptHandshake() (server)
 * or connectHandshake() (client) runs the TLS handshake, then send() and
 * receive() encrypt and decrypt. OpenSSL and Mbed TLS builds have their own
 * implementation files.
 */
class TlsSocket final : public pva::osal::ITcpSocket
{
public:
    /** @brief Which end of the TLS connection this is. */
    enum class Role { Server, Client };

    /**
     * @brief `inner`: connected socket; `ssl`: from TlsContext (server side) or
     *        TlsClientContext (client side, OpenSSL only).
     */
    TlsSocket(pva::osal::ITcpSocket* inner, SSL* ssl, Role role = Role::Server);
    /**
     * @brief Mbed TLS backend (Tls/TlsSocketMbed.cpp): the session set up by
     *        TlsContext::wrap().
     */
    TlsSocket(pva::osal::ITcpSocket* inner, MbedSession* session);
    ~TlsSocket() override;

    /**
     * @brief Run the server side of the TLS handshake, waiting at most
     *        `timeoutMs` for the client.
     *
     * On failure the TLS alert (if any) has been sent and `error` says why; the
     * caller closes the socket.
     */
    bool acceptHandshake(int timeoutMs, std::string& error);

    /**
     * @brief Client side (OpenSSL): run the handshake with the server, waiting
     *        at most `timeoutMs`.
     *
     * The server certificate has been verified (chain, validity, serverAuth)
     * when this returns true; credentials() then describes the SERVER (subject,
     * certificate ID, status PV).
     */
    bool connectHandshake(int timeoutMs, std::string& error);

    /**
     * @brief After a successful handshake: TLS, and the verified peer
     *        certificate (server side: the client's, if one was presented;
     *        client side: the server's). method/account are set later by the
     *        PVA connection validation; `peer` is filled in by the caller.
     */
    const PeerCredentials& credentials() const { return credentials_; }
    /**
     * @brief Who the peer is, filled by the handshake (method x509 when it sent
     *        a verified certificate).
     */
    PeerCredentials& credentials() { return credentials_; }

    /**
     * @brief Negotiated protocol and cipher suite, for logs ("TLSv1.3 ...").
     */
    std::string sessionDescription() const;

    /**
     * @brief The verified client certificate and the certificate that issued it
     *        (for its certificate-status check); null if none.
     *
     * Owned by the TLS session: valid while this socket exists (X509_up_ref to
     * keep).
     */
    X509* peerCertificate() const;
    X509* peerIssuer() const;

    // ---- ITcpSocket ---------------------------------------------------------
    /** @brief Not a listening socket: always false. */
    bool listen(uint16_t, int) override { return false; }
    /** @brief Not a listening socket: always null. */
    ITcpSocket* accept() override { return nullptr; }
    int send(const uint8_t* data, std::size_t size) override;
    int receive(uint8_t* data, std::size_t size) override;
    int receiveFor(uint8_t* data, std::size_t size, int timeoutMs) override;
    void setReceiveTimeoutSeconds(int seconds) override;
    void setSendTimeoutMilliseconds(int milliseconds) override;
    bool peerAddress(char* text, std::size_t size) const override;
    void shutdown() override;
    void close() override;

private:
    TlsSocket(const TlsSocket&) = delete;
    TlsSocket& operator=(const TlsSocket&) = delete;

    /**
     * @brief What an attempt to read decrypted data gave: data, a need for more
     *        network input, a clean close, or a failure.
     */
    enum class ReadResult { Data, NeedInput, Closed, Failed };

    /** @brief Under mutex_: decrypt into `data`. */
    ReadResult readLocked(uint8_t* data, std::size_t size, int& count);

    /**
     * @brief Under mutex_: send everything OpenSSL has produced (records,
     *        alerts, handshake messages) on the wrapped socket.
     */
    bool flushLocked();

    /** @brief Hand raw bytes received from the network to OpenSSL. */
    void feed(const uint8_t* raw, int count);

    bool handshake(int timeoutMs, std::string& error);
    void readCertificate();
    void markBroken();

    pva::osal::ITcpSocket* inner_;
    SSL* ssl_;
    BIO* in_;    ///< network -> OpenSSL (owned by ssl_)
    BIO* out_;   ///< OpenSSL -> network (owned by ssl_)
    pva::osal::IMutex* mutex_;
    pva::osal::Atomic<bool> broken_;
    bool established_;
    PeerCredentials credentials_;
    MbedSession* mbed_ = nullptr;   ///< Mbed TLS backend; null with OpenSSL
    Role role_ = Role::Server;
};

} // namespace spva
} // namespace paras

#endif /* PARAS_SPVA_TLS_SOCKET_H_ */
