// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file CertStatusTest.cpp
 * @brief Certificate-status classification (PVA/Spva/CertStatus): every branch
 *        of classify() and age(), and checkOcsp() on input that is not a usable
 *        OCSP response, for MC/DC coverage.
 *
 * Signed OCSP responses (good, revoked, foreign signer, another certificate,
 * stale) are tested end to end by tests/spva_status_test.py against FakePvacms.
 */
#include "Spva/CertStatus.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace paras::spva;

static int failures = 0;
#define CHECK(cond) do { if(!(cond)) { ++failures; \
    std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while(0)

static const int64_t NOW = 1800000000;          ///< 2027-01-15
static const int64_t HOUR = 3600;

/** @brief A verified OCSP result with `status` and its validity window. */
static OcspResult verified(OcspResult::Status status, int64_t thisUpdate, int64_t nextUpdate)
{
    OcspResult r;
    r.present = true;
    r.verified = true;
    r.status = status;
    r.thisUpdate = thisUpdate;
    r.nextUpdate = nextUpdate;
    return r;
}

/** @brief An OCSP result that could not be verified (`why`). */
static OcspResult unverified(const char* why)
{
    OcspResult r;
    r.present = true;
    r.error = why;
    return r;
}

/** @brief True when `text` contains `part`. */
static bool contains(const std::string& text, const char* part)
{
    return text.find(part) != std::string::npos;
}

/** @brief Checks: terminal states. */
static void testTerminalStates()
{
    const char* bad[] = { "REVOKED", "EXPIRED", "revoked", "Expired" };
    for(std::size_t i = 0; i < 4; ++i)
    {
        /* Believed without a signature, whatever the OCSP part says. */
        StatusReport r = classify(bad[i], OcspResult(), NOW, 0);
        CHECK(r.received && r.cls == StatusClass::Bad && r.authoritative);
        r = classify(bad[i], verified(OcspResult::Good, NOW, NOW + HOUR), NOW, 0);
        CHECK(r.cls == StatusClass::Bad);
    }
    /* Past the certificate's own notAfter: EXPIRED locally (spec 8.1). */
    StatusReport r = classify("VALID", verified(OcspResult::Good, NOW, NOW + HOUR), NOW, NOW - 1);
    CHECK(r.cls == StatusClass::Bad && r.authoritative && contains(r.detail, "validity ended"));
    r = classify("VALID", verified(OcspResult::Good, NOW, NOW + HOUR), NOW, NOW);   // not yet past
    CHECK(r.cls == StatusClass::Good);
}

/** @brief Checks: verified OCSP. */
static void testVerifiedOcsp()
{
    StatusReport r = classify("VALID", verified(OcspResult::Revoked, NOW, NOW + HOUR), NOW, 0);
    CHECK(r.cls == StatusClass::Bad && contains(r.detail, "revoked"));

    r = classify("VALID", verified(OcspResult::Unknown, NOW, NOW + HOUR), NOW, 0);
    CHECK(r.cls == StatusClass::Unknown && r.authoritative && contains(r.detail, "unknown"));

    /* Dated in the future, beyond the allowed clock difference. */
    r = classify("VALID", verified(OcspResult::Good, NOW + kClockSkewSeconds + 1, 0), NOW, 0);
    CHECK(r.cls == StatusClass::Unknown && r.authoritative && contains(r.detail, "future"));
    r = classify("VALID", verified(OcspResult::Good, NOW + kClockSkewSeconds, 0), NOW, 0);
    CHECK(r.cls == StatusClass::Good);

    /* Stale: past nextUpdate (plus skew). */
    r = classify("VALID", verified(OcspResult::Good, NOW - 2 * HOUR, NOW - kClockSkewSeconds - 1), NOW, 0);
    CHECK(r.cls == StatusClass::Unknown && r.authoritative && contains(r.detail, "no longer current"));
    r = classify("VALID", verified(OcspResult::Good, NOW - 2 * HOUR, NOW - kClockSkewSeconds), NOW, 0);
    CHECK(r.cls == StatusClass::Good);

    /* No nextUpdate: thisUpdate + the default validity. */
    r = classify("VALID", verified(OcspResult::Good, NOW - kDefaultStatusValiditySeconds
                                   - kClockSkewSeconds - 1, 0), NOW, 0);
    CHECK(r.cls == StatusClass::Unknown && contains(r.detail, "no longer current"));
    r = classify("VALID", verified(OcspResult::Good, NOW - 60, 0), NOW, 0);
    CHECK(r.cls == StatusClass::Good && r.validUntil == NOW - 60 + kDefaultStatusValiditySeconds);

    /* Neither date: GOOD with no limit, or limited by notAfter. */
    r = classify("VALID", verified(OcspResult::Good, 0, 0), NOW, 0);
    CHECK(r.cls == StatusClass::Good && r.validUntil == 0);
    r = classify("VALID", verified(OcspResult::Good, 0, 0), NOW, NOW + 10);
    CHECK(r.cls == StatusClass::Good && r.validUntil == NOW + 10);

    /* nextUpdate after notAfter: GOOD until notAfter; before: until nextUpdate. */
    r = classify("VALID", verified(OcspResult::Good, NOW, NOW + HOUR), NOW, NOW + 60);
    CHECK(r.cls == StatusClass::Good && r.validUntil == NOW + 60);
    r = classify("VALID", verified(OcspResult::Good, NOW, NOW + HOUR), NOW, NOW + 2 * HOUR);
    CHECK(r.cls == StatusClass::Good && r.validUntil == NOW + HOUR && r.authoritative);

    /* OCSP good but the lifecycle state says otherwise: the state wins. */
    const char* waiting[] = { "PENDING", "PENDING_APPROVAL", "PENDING_RENEWAL", "UNKNOWN" };
    for(std::size_t i = 0; i < 4; ++i)
    {
        r = classify(waiting[i], verified(OcspResult::Good, NOW, NOW + HOUR), NOW, 0);
        CHECK(r.cls == StatusClass::Unknown && r.authoritative && contains(r.detail, waiting[i]));
    }
    /* No state text: the signed OCSP response decides. */
    r = classify("", verified(OcspResult::Good, NOW, NOW + HOUR), NOW, 0);
    CHECK(r.cls == StatusClass::Good);
    r = classify("valid", verified(OcspResult::Good, NOW, NOW + HOUR), NOW, 0);
    CHECK(r.cls == StatusClass::Good && r.state == "VALID");
}

/** @brief Checks: unverified. */
static void testUnverified()
{
    /* VALID that no signature confirms: waited on, not acted on. */
    StatusReport r = classify("VALID", unverified("signature bad"), NOW, 0);
    CHECK(r.cls == StatusClass::Unknown && !r.authoritative && contains(r.detail, "signature bad"));
    r = classify("VALID", OcspResult(), NOW, 0);
    CHECK(r.cls == StatusClass::Unknown && !r.authoritative);

    /* Other non-terminal states: authoritative UNKNOWN (give-up applies). */
    r = classify("PENDING_APPROVAL", unverified("none"), NOW, 0);
    CHECK(r.cls == StatusClass::Unknown && r.authoritative && r.detail.empty());
    r = classify("", OcspResult(), NOW, 0);
    CHECK(r.cls == StatusClass::Unknown && r.authoritative && contains(r.detail, "no state"));
}

/** @brief Checks: age. */
static void testAge()
{
    StatusReport none;
    CHECK(!age(none, NOW, NOW - 1).received);              // nothing received: unchanged

    StatusReport good = classify("VALID", verified(OcspResult::Good, NOW, NOW + HOUR), NOW, 0);
    CHECK(age(good, NOW + HOUR, 0).cls == StatusClass::Good);
    CHECK(age(good, NOW + HOUR + kClockSkewSeconds, 0).cls == StatusClass::Good);
    StatusReport aged = age(good, NOW + HOUR + kClockSkewSeconds + 1, 0);
    CHECK(aged.cls == StatusClass::Unknown && aged.authoritative && contains(aged.detail, "no fresh status"));

    /* No limit known: stays GOOD. */
    StatusReport open = classify("VALID", verified(OcspResult::Good, 0, 0), NOW, 0);
    CHECK(age(open, NOW + 100 * HOUR, 0).cls == StatusClass::Good);

    /* notAfter passed: BAD, whatever the report was. */
    aged = age(good, NOW + 10, NOW + 5);
    CHECK(aged.cls == StatusClass::Bad && aged.state == "EXPIRED");
    StatusReport unknown = classify("PENDING", OcspResult(), NOW, 0);
    CHECK(age(unknown, NOW + 10, NOW + 5).cls == StatusClass::Bad);
    CHECK(age(unknown, NOW + 10, 0).cls == StatusClass::Unknown);   // no notAfter, not GOOD: unchanged

    /* Already BAD: unchanged. */
    StatusReport bad = classify("REVOKED", OcspResult(), NOW, 0);
    aged = age(bad, NOW + 10, NOW + 5);
    CHECK(aged.cls == StatusClass::Bad && aged.state == "REVOKED");
}

/** @brief Checks: OCSP input. */
static void testOcspInput()
{
    std::vector<uint8_t> none;
    OcspResult r = checkOcsp(none, nullptr, nullptr, nullptr);
    CHECK(!r.present && !r.verified && contains(r.error, "no OCSP response"));

    std::vector<uint8_t> junk(16, 0xAB);
    r = checkOcsp(junk, nullptr, nullptr, nullptr);
    CHECK(r.present && !r.verified && contains(r.error, "not known"));

    CHECK(certificateNotAfter(nullptr) == 0);
}

/** @brief Checks: text. */
static void testText()
{
    CHECK(std::string(className(StatusClass::Good)) == "GOOD");
    CHECK(std::string(className(StatusClass::Bad)) == "BAD");
    CHECK(std::string(className(StatusClass::Unknown)) == "UNKNOWN");
    StatusReport good = classify("VALID", verified(OcspResult::Good, NOW, NOW + HOUR), NOW, 0);
    CHECK(contains(good.describe(), "GOOD (VALID; OCSP signature verified; current until 2027-"));
    StatusReport empty;
    CHECK(empty.describe() == "UNKNOWN (no state)");
}

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    testTerminalStates();
    testVerifiedOcsp();
    testUnverified();
    testAge();
    testOcspInput();
    testText();
    if(failures != 0)
    {
        std::printf("CertStatusTest: FAIL (%d)\n", failures);
        return 1;
    }
    std::printf("CertStatusTest: PASS (terminal states, signed OCSP good/revoked/unknown/stale/"
                "future, lifecycle vs OCSP, unsigned VALID, freshness, notAfter)\n");
    return 0;
}
