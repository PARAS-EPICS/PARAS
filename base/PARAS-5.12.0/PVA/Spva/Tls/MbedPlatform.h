/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file MbedPlatform.h
 * @brief What the Mbed TLS backend needs from the platform, in one place:
 *
 *   - entropy:  paras_spva_entropy(), C linkage, called by Mbed TLS through
 *               mbedtls_hardware_poll(). Linux: getrandom() (here). A board
 *               provides its own (TRNG in the PL, ADC noise, ...); without
 *               one an RTOS image has no TLS, said in the log.
 *   - time:     the OSAL wall clock (RTC, SNTP or timing system) for
 *               certificate validity; the OSAL monotonic clock for TLS timers
 *   - one lock: Mbed TLS is built without its own threading (PSA keeps
 *               global state), so every call into it is made under mbedLock()
 *
 * mbedInit() runs once (psa_crypto_init, the random generator) before the
 * first TLS context; false (with `error`) when no entropy source works.
 */
#ifndef PARAS_SPVA_MBED_PLATFORM_H_
#define PARAS_SPVA_MBED_PLATFORM_H_

#include <cstddef>
#include <string>

#include "OSAL/OSALMutex.h"

extern "C" {
/**
 * @brief Fill `buffer` with up to `size` bytes of entropy; the number of bytes
 *        written, or -1 if the source failed.
 *
 * A weak default exists on every OS: Linux reads the kernel's generator, an
 * RTOS answers -1 ("no source").
 */
int paras_spva_entropy(unsigned char* buffer, std::size_t size);
}

struct mbedtls_ctr_drbg_context;

namespace paras {
namespace spva {

bool mbedInit(std::string& error);
pva::osal::IMutex& mbedLock();
/** @brief The random generator for mbedtls_ssl_conf_rng / pk checks. */
int mbedRandom(void* context, unsigned char* output, std::size_t size);
mbedtls_ctr_drbg_context* mbedDrbg();
/** @brief mbedtls_strerror() as a string. */
std::string mbedError(int code);
/**
 * @brief "Not before"/"not after" check needs the clock: false before the OSAL
 *        wall clock is set (RTOS without RTC or SNTP yet).
 */
bool mbedClockValid();

} // namespace spva
} // namespace paras

#endif /* PARAS_SPVA_MBED_PLATFORM_H_ */
