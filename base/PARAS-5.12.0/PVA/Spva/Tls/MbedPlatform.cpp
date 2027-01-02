// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file MbedPlatform.cpp
 * @brief Entropy, time and the global lock for the Mbed TLS backend (see
 *        MbedPlatform.h and paras_mbedtls_config.h).
 */
#include "MbedPlatform.h"

#include <cstdio>
#include <cstring>

#include "mbedtls/ctr_drbg.h"
#include "mbedtls/entropy.h"
#include "mbedtls/error.h"
#include "mbedtls/platform.h"
#include "mbedtls/platform_time.h"
#include "psa/crypto.h"

#include "OSAL/OSALTime.h"
#include "../../PVALog.h"

#if defined(__linux__)
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
#if defined(__has_include)
#if __has_include(<sys/random.h>)
#include <sys/random.h>
#define PARAS_HAVE_GETRANDOM 1
#endif
#endif
#endif

/* ---- Entropy ---------------------------------------------------------------- */

#if defined(__linux__)
/**
 * @brief Linux: the kernel's generator (getrandom, else /dev/urandom).
 *
 * A board build replaces nothing here; the boards are not Linux.
 */
extern "C" __attribute__((weak)) int paras_spva_entropy(unsigned char* buffer, std::size_t size)
{
#if defined(PARAS_HAVE_GETRANDOM)
    const ssize_t n = getrandom(buffer, size, 0);
    if(n >= 0)
        return static_cast<int>(n);
#endif
    const int fd = ::open("/dev/urandom", O_RDONLY);
    if(fd < 0)
        return -1;
    const ssize_t n2 = ::read(fd, buffer, size);
    ::close(fd);
    return n2 < 0 ? -1 : static_cast<int>(n2);
}
#else
/**
 * @brief RTOS without a board entropy source: no TLS.
 *
 * The board provides a strong paras_spva_entropy() (PL TRNG, ADC noise;
 * OSAL/FreeRTOS/zynqmp/paras_entropy.c).
 */
extern "C" __attribute__((weak)) int paras_spva_entropy(unsigned char*, std::size_t)
{
    return -1;
}
#endif

/** @brief Mbed TLS entry point (MBEDTLS_ENTROPY_HARDWARE_ALT). */
extern "C" int mbedtls_hardware_poll(void* data, unsigned char* output, size_t len, size_t* olen)
{
    (void)data;
    const int n = paras_spva_entropy(output, len);
    if(n < 0)
    {
        *olen = 0;
        return MBEDTLS_ERR_ENTROPY_SOURCE_FAILED;
    }
    *olen = static_cast<size_t>(n);
    return 0;
}

/* ---- Time ----------------------------------------------------------------------- */

namespace {

mbedtls_time_t parasTime(mbedtls_time_t* t);

} // namespace

/** @brief MBEDTLS_PLATFORM_STD_TIME (paras_mbedtls_config.h). */
extern "C" time_t paras_mbedtls_time(time_t* timer)
{
    return parasTime(timer);
}

namespace {

/**
 * @brief The current time for Mbed TLS (certificate validity), from the OSAL
 *        clock; 0 when it is not set.
 */
mbedtls_time_t parasTime(mbedtls_time_t* t)
{
    pva::osal::TimeStamp now;
    const mbedtls_time_t seconds = pva::osal::getCurrentTime(now)
                                   ? static_cast<mbedtls_time_t>(now.secondsPastEpoch) : 0;
    if(t != nullptr)
        *t = seconds;
    return seconds;
}

} // namespace

/**
 * @brief MBEDTLS_PLATFORM_MS_TIME_ALT: TLS 1.3 timers (ticket ages; unused
 *        here).
 */
extern "C" mbedtls_ms_time_t mbedtls_ms_time(void)
{
    return static_cast<mbedtls_ms_time_t>(pva::osal::monotonicMilliseconds());
}

namespace paras {
namespace spva {

namespace {
mbedtls_entropy_context g_entropy;
mbedtls_ctr_drbg_context g_drbg;
bool g_ready = false;
std::string g_failure;
} // namespace

/**
 * @brief The one mutex around Mbed TLS calls that share state (the random
 *        generator, freeing contexts).
 */
pva::osal::IMutex& mbedLock()
{
    static pva::osal::IMutex* lock = pva::osal::createMutex();
    return *lock;
}

std::string mbedError(int code)
{
    char text[160];
    mbedtls_strerror(code, text, sizeof(text));
    return text;
}

bool mbedClockValid()
{
    pva::osal::TimeStamp now;
    /* Anything before 2020 is an unset clock (RTOS tick clock from 1970). */
    return pva::osal::getCurrentTime(now) && now.secondsPastEpoch > 1577836800;
}

/**
 * @brief Once per process: set up mbedTLS (PSA crypto and the random generator,
 *        seeded from the platform entropy source, which must answer first).
 */
bool mbedInit(std::string& error)
{
    pva::osal::LockGuard lock(mbedLock());
    if(g_ready)
        return true;
    if(!g_failure.empty())
    {
        error = g_failure;
        return false;
    }
    mbedtls_platform_set_time(parasTime);

    /* The entropy source must answer before anything depends on it. */
    unsigned char probe[16];
    if(paras_spva_entropy(probe, sizeof(probe)) <= 0)
    {
        g_failure = "no entropy source (the board must provide paras_spva_entropy(): "
                    "TRNG or ADC noise)";
        error = g_failure;
        return false;
    }
    std::memset(probe, 0, sizeof(probe));

    const psa_status_t status = psa_crypto_init();
    if(status != PSA_SUCCESS)
    {
        char text[48];                    // no std::to_string: newlib -std=c++11
        std::snprintf(text, sizeof(text), "psa_crypto_init failed (%d)", static_cast<int>(status));
        g_failure = text;
        error = g_failure;
        return false;
    }
    mbedtls_entropy_init(&g_entropy);
    mbedtls_ctr_drbg_init(&g_drbg);
    static const unsigned char personal[] = "PARAS SPVA server";
    const int rc = mbedtls_ctr_drbg_seed(&g_drbg, mbedtls_entropy_func, &g_entropy, personal,
                                         sizeof(personal) - 1);
    if(rc != 0)
    {
        g_failure = "random generator not seeded: " + mbedError(rc);
        error = g_failure;
        return false;
    }
    g_ready = true;
    return true;
}

int mbedRandom(void* context, unsigned char* output, std::size_t size)
{
    (void)context;
    return mbedtls_ctr_drbg_random(&g_drbg, output, size);
}

/**
 * @brief The shared random number generator (seeded once by
 *        mbedInit()).
 */
mbedtls_ctr_drbg_context* mbedDrbg()
{
    return &g_drbg;
}

} // namespace spva
} // namespace paras
