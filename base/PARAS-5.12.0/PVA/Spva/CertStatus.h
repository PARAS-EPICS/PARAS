/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file CertStatus.h
 * @brief Certificate status for Secure PVA (SPVA spec sections 7 and 8):
 *        reading one update of a cert-status PV
 *        (CERT:STATUS:\<issuer>:\<serial>, published by PVACMS) into a status
 *        class.
 *
 *   GOOD     VALID, confirmed by a signed OCSP response
 *   BAD      REVOKED or EXPIRED: the connection is closed
 *   UNKNOWN  anything else: PENDING, PENDING_APPROVAL, UNKNOWN, no fresh
 *            status, or a VALID that no signed OCSP response confirms
 *
 * Trust. The PV arrives over plain PVA, so its `state` text could come from
 * anyone on the network. A status counts as GOOD only when the
 * `ocsp_response` field holds an OCSP response (RFC 6960) that
 *   - is signed by the certificate's issuer, or by a responder the issuer
 *     delegated (OCSP signing), chaining to our trust anchors,
 *   - names this certificate (issuer name and key hash, serial number),
 *   - says "good", and is current (thisUpdate/nextUpdate).
 * REVOKED and EXPIRED are believed without a signature: acting on them can
 * only close a connection, which an attacker on the path could do anyway.
 * The issuer part of the PV name is never trusted (spec 17.5): the OCSP
 * certificate ID is matched against the issuer that path validation found.
 */
#ifndef PARAS_SPVA_CERT_STATUS_H_
#define PARAS_SPVA_CERT_STATUS_H_

#include <stdint.h>
#include <string>
#include <vector>

typedef struct x509_st X509;
typedef struct x509_store_st X509_STORE;

namespace paras {
namespace spva {

/**
 * @brief What a certificate status means for a session: GOOD (use it), BAD
 *        (revoked or expired: close it) or UNKNOWN (no usable status yet: pause
 *        it).
 */
enum class StatusClass { Unknown, Good, Bad };

const char* className(StatusClass c);

/** @brief What the OCSP response of one update says, after checking it. */
struct OcspResult
{
    bool present = false;       ///< ocsp_response not empty
    bool verified = false;      ///< signature, signer and certificate ID checked
    /** @brief The OCSP status of the certificate: good, revoked or unknown. */
    enum Status { Good, Revoked, Unknown } status = Unknown;
    int64_t thisUpdate = 0;     ///< POSIX seconds; 0 if absent
    int64_t nextUpdate = 0;     ///< POSIX seconds; 0 if absent
    std::string error;          ///< why not verified
};

/**
 * @brief Check `der` (an OCSP response) for `cert`, issued by `issuer`, against
 *        the trust anchors in `trust`.
 */
OcspResult checkOcsp(const std::vector<uint8_t>& der, X509* cert, X509* issuer, X509_STORE* trust);

/** @brief The status of a certificate as the connection logic uses it. */
struct StatusReport
{
    bool received = false;       ///< at least one update arrived
    StatusClass cls = StatusClass::Unknown;
    /**
     * @brief Counts for the give-up rule (spec 7.3.1): a status the endpoint
     *        may act on.
     *
     * False only for a VALID not (yet) confirmed by a signed OCSP response:
     * that is waited on, not given up on.
     */
    bool authoritative = false;
    std::string state;           ///< the PV's state text (VALID, REVOKED, ...)
    int64_t validUntil = 0;      ///< GOOD until then (POSIX seconds); 0: no limit known
    std::string detail;          ///< for logs

    std::string describe() const;
};

/**
 * @brief Seconds a GOOD status stays current when the OCSP response gives no
 *        nextUpdate (PVACMS default: EPICS_PVACMS_CERT_STATUS_VALIDITY_MINS =
 *        30).
 */
constexpr int64_t kDefaultStatusValiditySeconds = 30 * 60;

/** @brief Allowed clock difference to the status service. */
constexpr int64_t kClockSkewSeconds = 300;

/**
 * @brief One update: the PV's state text and its OCSP response, at `now`.
 *
 * `notAfter` is the certificate's own end of validity (EXPIRED after it, spec
 * 8.1 lets every holder derive that locally); 0 if unknown.
 */
StatusReport classify(const std::string& state, const OcspResult& ocsp, int64_t now, int64_t notAfter);

/**
 * @brief A report re-examined later with no new update: a GOOD past validUntil
 *        becomes UNKNOWN (spec 4.7.2), anything past notAfter BAD.
 */
StatusReport age(const StatusReport& report, int64_t now, int64_t notAfter);

/** @brief End of a certificate's validity (POSIX seconds), 0 if unreadable. */
int64_t certificateNotAfter(X509* cert);

} // namespace spva
} // namespace paras

#endif /* PARAS_SPVA_CERT_STATUS_H_ */
