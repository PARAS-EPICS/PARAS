/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file PeerCredentials.h
 * @brief Who is on the other end of one PVA connection, as the server's access
 *        control sees it.
 *
 * The fields are the per-connection authorization inputs of the SPVA
 * specification, section 11.1:
 *
 *   method     "x509"      the client selected x509 and presented a
 *                          certificate that verified against our trust
 *                          anchors during the TLS handshake
 *              "ca"        the client gave an (advisory) user name
 *              "anonymous" no credentials
 *   account    x509: the certificate's CN; ca: the user name given;
 *              anonymous: "anonymous"
 *   authority  x509 only: CN of each certificate in the verified chain above
 *              the client's own, from the issuing CA up to the root
 *   host       ca: the host name the client gave (advisory); else empty
 *   peer       client address (numeric)
 *   isTLS      the connection is TLS protected
 *
 * Plain header (std types only, no OpenSSL) so the PVA code can carry it in
 * every build.
 */
#ifndef PARAS_SPVA_PEER_CREDENTIALS_H_
#define PARAS_SPVA_PEER_CREDENTIALS_H_

#include <stdint.h>
#include <string>
#include <vector>

namespace paras {
namespace spva {

/**
 * @brief Who the peer of a connection is: the authentication method and account
 *        (anonymous, ca or x509), its host, its address, whether it came over
 *        TLS, and the details of its verified certificate.
 */
struct PeerCredentials
{
    std::string method = "anonymous";
    std::string account = "anonymous";
    std::vector<std::string> authority;
    std::string host;
    std::string peer;
    bool isTLS = false;

    // ---- From the verified client certificate (TLS with a certificate) ----
    bool hasCertificate = false;
    std::string subject;           ///< "CN=\<x>, O=\<y>[, OU=\<z>...]" (section 5.3)
    std::string organization;      ///< O
    std::string organizationUnit;  ///< OU (innermost first, ";" between units)
    /**
     * @brief Certificate identity for the cert-status protocol (section 7.1):
     *        \<issuer-skid>:\<serial>, e.g. 27975e6b:07246297371190731775.
     */
    std::string certId;
    /**
     * @brief SPvaCertStatusURI extension (section 4.3): the PV publishing this
     *        certificate's status; empty when the certificate does not carry
     *        it.
     */
    std::string statusPv;

    /** @brief One line for logs: "x509 CN=op1, O=TIFR from 10.0.0.5". */
    std::string describe() const
    {
        std::string text = method;
        if(method == "x509")
            text += " " + subject;
        else if(method == "ca")
            text += " user '" + account + "'";
        if(!peer.empty())
            text += " from " + peer;
        if(isTLS && method != "x509")
            text += " (TLS)";
        return text;
    }
};

} // namespace spva
} // namespace paras

#endif /* PARAS_SPVA_PEER_CREDENTIALS_H_ */
