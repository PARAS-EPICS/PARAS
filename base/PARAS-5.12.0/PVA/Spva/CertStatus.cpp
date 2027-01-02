// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file CertStatus.cpp
 * @brief OCSP checking and status classification (see CertStatus.h).
 */
#include "CertStatus.h"

#include <cctype>
#include <cstring>
#include <ctime>

#include <openssl/asn1.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/ocsp.h>
#include <openssl/x509.h>

namespace paras {
namespace spva {

namespace {

/** @brief An ASN.1 time as POSIX seconds (0 when absent or unreadable). */
int64_t asnTime(const ASN1_GENERALIZEDTIME* t)
{
    if(t == nullptr)
        return 0;
    struct tm parts;
    std::memset(&parts, 0, sizeof(parts));
    if(ASN1_TIME_to_tm(t, &parts) != 1)
        return 0;
    return static_cast<int64_t>(timegm(&parts));
}

/** @brief `text` in upper case (status names compare without case). */
std::string upper(const std::string& text)
{
    std::string out(text);
    for(std::size_t i = 0; i < out.size(); ++i)
        out[i] = static_cast<char>(std::toupper(static_cast<unsigned char>(out[i])));
    return out;
}

/**
 * @brief The last OpenSSL error as text, and the OpenSSL error queue cleared
 *        (empty when there was none).
 */
std::string lastError()
{
    const unsigned long code = ERR_peek_last_error();
    ERR_clear_error();
    if(code == 0)
        return std::string();
    char text[256];
    ERR_error_string_n(code, text, sizeof(text));
    return text;
}

/** @brief POSIX seconds as "YYYY-MM-DD HH:MM:SSZ" (UTC), for logs. */
std::string timeText(int64_t t)
{
    char text[32] = "";
    const time_t value = static_cast<time_t>(t);
    struct tm parts;
    if(gmtime_r(&value, &parts) != nullptr)
        std::strftime(text, sizeof(text), "%Y-%m-%d %H:%M:%SZ", &parts);
    return text;
}

/**
 * @brief The single response for `cert`: its certificate ID must name the same
 *        issuer key, issuer name and serial, with whatever hash the responder
 *        used.
 */
OCSP_SINGLERESP* findResponse(OCSP_BASICRESP* basic, X509* cert, X509* issuer)
{
    const int count = OCSP_resp_count(basic);
    for(int i = 0; i < count; ++i)
    {
        OCSP_SINGLERESP* single = OCSP_resp_get0(basic, i);
        const OCSP_CERTID* id = OCSP_SINGLERESP_get0_id(single);
        ASN1_OBJECT* hashAlgorithm = nullptr;
        if(id == nullptr ||
           OCSP_id_get0_info(nullptr, &hashAlgorithm, nullptr, nullptr,
                             const_cast<OCSP_CERTID*>(id)) != 1)
            continue;
        const EVP_MD* md = EVP_get_digestbyobj(hashAlgorithm);
        if(md == nullptr)
            continue;
        OCSP_CERTID* ours = OCSP_cert_to_id(md, cert, issuer);
        const bool same = ours != nullptr && OCSP_id_cmp(ours, id) == 0;
        OCSP_CERTID_free(ours);
        if(same)
            return single;
    }
    return nullptr;
}

} // namespace

/** @brief "GOOD", "BAD" or "UNKNOWN". */
const char* className(StatusClass c)
{
    switch(c)
    {
    case StatusClass::Good: return "GOOD";
    case StatusClass::Bad: return "BAD";
    default: return "UNKNOWN";
    }
}

/**
 * @brief The report as one line for logs: class, state, detail and, for GOOD,
 *        until when it is current.
 */
std::string StatusReport::describe() const
{
    std::string text = std::string(className(cls)) + " (" + (state.empty() ? "no state" : state);
    if(!detail.empty())
        text += "; " + detail;
    if(cls == StatusClass::Good && validUntil != 0)
        text += "; current until " + timeText(validUntil);
    return text + ")";
}

/**
 * @brief Check a DER OCSP response for cert: parse it, verify its signature (by
 *        the issuer or a certificate the issuer made for OCSP signing, chained
 *        to the trust anchors), and find the entry for this certificate.
 */
OcspResult checkOcsp(const std::vector<uint8_t>& der, X509* cert, X509* issuer, X509_STORE* trust)
{
    OcspResult result;
    result.present = !der.empty();
    if(!result.present)
    {
        result.error = "no OCSP response in the status update";
        return result;
    }
    if(cert == nullptr || issuer == nullptr || trust == nullptr)
    {
        result.error = "certificate or issuer not known";
        return result;
    }

    const unsigned char* p = der.data();
    OCSP_RESPONSE* response = d2i_OCSP_RESPONSE(nullptr, &p, static_cast<long>(der.size()));
    if(response == nullptr)
    {
        result.error = "ocsp_response is not an OCSP response";
        ERR_clear_error();
        return result;
    }
    OCSP_BASICRESP* basic = nullptr;
    if(OCSP_response_status(response) != OCSP_RESPONSE_STATUS_SUCCESSFUL ||
       (basic = OCSP_response_get1_basic(response)) == nullptr)
    {
        result.error = "OCSP response is not a successful basic response";
        OCSP_RESPONSE_free(response);
        ERR_clear_error();
        return result;
    }

    /* The issuer is offered as a possible signer; OpenSSL accepts the issuer
     * itself or a certificate it issued for OCSP signing, chained to `trust`. */
    STACK_OF(X509)* signers = sk_X509_new_null();
    sk_X509_push(signers, issuer);
    const int verified = OCSP_basic_verify(basic, signers, trust, 0);
    sk_X509_free(signers);

    if(verified != 1)
        result.error = "OCSP signature not verified: " + lastError();
    else if(OCSP_SINGLERESP* single = findResponse(basic, cert, issuer))
    {
        int reason = 0;
        ASN1_GENERALIZEDTIME* revoked = nullptr;
        ASN1_GENERALIZEDTIME* thisUpdate = nullptr;
        ASN1_GENERALIZEDTIME* nextUpdate = nullptr;
        const int status = OCSP_single_get0_status(single, &reason, &revoked, &thisUpdate, &nextUpdate);
        result.verified = true;
        result.status = status == V_OCSP_CERTSTATUS_GOOD ? OcspResult::Good
                      : status == V_OCSP_CERTSTATUS_REVOKED ? OcspResult::Revoked
                      : OcspResult::Unknown;
        result.thisUpdate = asnTime(thisUpdate);
        result.nextUpdate = asnTime(nextUpdate);
    }
    else
        result.error = "OCSP response does not name this certificate (issuer or serial differ)";

    OCSP_BASICRESP_free(basic);
    OCSP_RESPONSE_free(response);
    ERR_clear_error();
    return result;
}

/**
 * @brief Turn a status PV's state text and its OCSP response into GOOD, BAD or
 *        UNKNOWN.
 *
 * REVOKED and EXPIRED are believed as they come (closing is the safe side);
 * VALID counts as GOOD only with a signed, current OCSP "good"; a PENDING-type
 * state wins over an OCSP "good".
 */
StatusReport classify(const std::string& stateText, const OcspResult& ocsp, int64_t now, int64_t notAfter)
{
    StatusReport report;
    report.received = true;
    report.state = upper(stateText);

    /* Terminal states, believed as they come (closing is the safe side). */
    if(report.state == "REVOKED" || report.state == "EXPIRED")
    {
        report.cls = StatusClass::Bad;
        report.authoritative = true;
        return report;
    }
    if(notAfter != 0 && now > notAfter)
    {
        report.cls = StatusClass::Bad;
        report.authoritative = true;
        report.detail = "certificate validity ended " + timeText(notAfter);
        return report;
    }

    if(ocsp.verified)
    {
        if(ocsp.status == OcspResult::Revoked)
        {
            report.cls = StatusClass::Bad;
            report.authoritative = true;
            report.detail = "OCSP: revoked";
            return report;
        }
        if(ocsp.status == OcspResult::Unknown)
        {
            report.authoritative = true;
            report.detail = "OCSP: unknown";
            return report;
        }
        /* OCSP good: current? (RFC 6960 4.2.2.1, with clock skew) */
        if(ocsp.thisUpdate > now + kClockSkewSeconds)
        {
            report.authoritative = true;
            report.detail = "OCSP response dated in the future (clock difference?)";
            return report;
        }
        const int64_t until = ocsp.nextUpdate != 0 ? ocsp.nextUpdate
                            : (ocsp.thisUpdate != 0 ? ocsp.thisUpdate + kDefaultStatusValiditySeconds : 0);
        if(until != 0 && now > until + kClockSkewSeconds)
        {
            report.authoritative = true;
            report.detail = "OCSP response no longer current (" + timeText(until) + ")";
            return report;
        }
        if(report.state != "VALID" && !report.state.empty())
        {
            /* PENDING / PENDING_APPROVAL / UNKNOWN with an OCSP "good":
             * the lifecycle state wins (spec 8.4). */
            report.authoritative = true;
            report.detail = "OCSP good, but the certificate is " + report.state;
            return report;
        }
        report.cls = StatusClass::Good;
        report.authoritative = true;
        report.validUntil = until;
        if(notAfter != 0 && (report.validUntil == 0 || notAfter < report.validUntil))
            report.validUntil = notAfter;
        report.detail = "OCSP signature verified";
        return report;
    }

    /* Not confirmed by a signed OCSP response. */
    if(report.state == "VALID")
    {
        report.authoritative = false;        // wait for a signed status
        report.detail = "VALID not confirmed: " + ocsp.error;
        return report;
    }
    report.authoritative = true;             // PENDING, PENDING_APPROVAL, UNKNOWN, ...
    if(report.state.empty())
        report.detail = "no state in the status update";
    return report;
}

/**
 * @brief Re-evaluate a report as time passes: past the certificate's notAfter
 *        it is BAD (EXPIRED); a GOOD whose OCSP validity has run out (beyond
 *        the allowed clock skew) becomes UNKNOWN until a fresh status arrives.
 */
StatusReport age(const StatusReport& report, int64_t now, int64_t notAfter)
{
    StatusReport aged = report;
    if(!report.received)
        return aged;
    if(notAfter != 0 && now > notAfter && report.cls != StatusClass::Bad)
    {
        aged.cls = StatusClass::Bad;
        aged.authoritative = true;
        aged.state = "EXPIRED";
        aged.detail = "certificate validity ended " + timeText(notAfter);
        return aged;
    }
    if(report.cls == StatusClass::Good && report.validUntil != 0 &&
       now > report.validUntil + kClockSkewSeconds)
    {
        aged.cls = StatusClass::Unknown;
        aged.authoritative = true;
        aged.detail = "no fresh status since " + timeText(report.validUntil);
    }
    return aged;
}

int64_t certificateNotAfter(X509* cert)
{
    if(cert == nullptr)
        return 0;
    const ASN1_TIME* end = X509_get0_notAfter(cert);
    if(end == nullptr)
        return 0;
    struct tm parts;
    std::memset(&parts, 0, sizeof(parts));
    if(ASN1_TIME_to_tm(end, &parts) != 1)
        return 0;
    return static_cast<int64_t>(timegm(&parts));
}

} // namespace spva
} // namespace paras
