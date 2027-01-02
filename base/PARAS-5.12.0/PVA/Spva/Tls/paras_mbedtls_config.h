/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file paras_mbedtls_config.h
 * @brief Mbed TLS 3.6 configuration for the PARAS SPVA server
 *        (PARAS_TLS_BACKEND= mbedtls): TLS 1.3 only, server side, the SPVA
 *        profile (spec section 3), nothing else.
 *
 * Used for every OS, Linux included, so that the board's TLS code is tested on
 * the host exactly as it runs on FreeRTOS:
 *
 *   - no file system, no sockets, no OS entropy inside Mbed TLS: PARAS hands
 *     it memory buffers (TlsSocketMbed.cpp), files it read itself, and
 *     entropy through mbedtls_hardware_poll() (MbedPlatform.cpp), which asks
 *     paras_spva_entropy(): the OS on Linux, the board's TRNG on the boards
 *   - time through PARAS (OSAL wall clock, calibrated from the RTC, SNTP or
 *     a timing system), needed to check certificate validity
 *   - deterministic ECDSA (RFC 6979): a signature never depends on the
 *     quality of the random generator
 *
 * Built with -DMBEDTLS_CONFIG_FILE='"paras_mbedtls_config.h"'.
 */
#ifndef PARAS_MBEDTLS_CONFIG_H
#define PARAS_MBEDTLS_CONFIG_H

/* ---- Platform ------------------------------------------------------------ */
#define MBEDTLS_PLATFORM_C
#define MBEDTLS_HAVE_ASM
#define MBEDTLS_HAVE_TIME
#define MBEDTLS_HAVE_TIME_DATE
#define MBEDTLS_PLATFORM_TIME_ALT          /* mbedtls_platform_set_time(): PARAS wall clock */
#define MBEDTLS_PLATFORM_MS_TIME_ALT       /* mbedtls_ms_time(): PARAS monotonic clock */
/* The initial value of mbedtls_time (before mbedtls_platform_set_time):
 * PARAS's clock function, not the C library's time(), which on bare-metal
 * newlib needs a _gettimeofday() syscall the boards do not have. */
#include <time.h>
#ifdef __cplusplus
extern "C"
#endif
time_t paras_mbedtls_time(time_t* timer);
#define MBEDTLS_PLATFORM_STD_TIME          paras_mbedtls_time
#define MBEDTLS_NO_PLATFORM_ENTROPY        /* no /dev/urandom etc. inside Mbed TLS */
#define MBEDTLS_ENTROPY_HARDWARE_ALT       /* mbedtls_hardware_poll() -> paras_spva_entropy() */
#define MBEDTLS_ERROR_C                    /* mbedtls_strerror() for the logs */

/* ---- Random numbers ------------------------------------------------------ */
#define MBEDTLS_ENTROPY_C
#define MBEDTLS_CTR_DRBG_C
#define MBEDTLS_HMAC_DRBG_C                /* deterministic ECDSA */

/**
 * @brief ---- Cryptography (PSA, as TLS 1.3 requires)
 *        -----------------------------
 */
#define MBEDTLS_PSA_CRYPTO_C
#define MBEDTLS_USE_PSA_CRYPTO
#define MBEDTLS_CIPHER_C
#define MBEDTLS_MD_C
#define MBEDTLS_AES_C
#define MBEDTLS_GCM_C
#define MBEDTLS_CHACHA20_C
#define MBEDTLS_POLY1305_C
#define MBEDTLS_CHACHAPOLY_C
#define MBEDTLS_SHA224_C
#define MBEDTLS_SHA256_C
#define MBEDTLS_SHA384_C
#define MBEDTLS_SHA512_C
#define MBEDTLS_HKDF_C
#define MBEDTLS_BIGNUM_C
#define MBEDTLS_ECP_C
#define MBEDTLS_ECDH_C
#define MBEDTLS_ECDSA_C
#define MBEDTLS_ECDSA_DETERMINISTIC
#define MBEDTLS_ECP_DP_SECP256R1_ENABLED
#define MBEDTLS_ECP_DP_SECP384R1_ENABLED
#define MBEDTLS_ECP_DP_CURVE25519_ENABLED
#define MBEDTLS_ECP_NIST_OPTIM
#define MBEDTLS_RSA_C                      /* verify RSA peers and RSA-signed certificates */
#define MBEDTLS_PKCS1_V15                  /* RSA certificate signatures */
#define MBEDTLS_PKCS1_V21                  /* RSA-PSS (TLS 1.3 CertificateVerify) */
#define MBEDTLS_GENPRIME                   /* required by RSA in PSA builds */
#define MBEDTLS_PK_C
#define MBEDTLS_PK_PARSE_C
#define MBEDTLS_PKCS5_C                    /* encrypted PKCS#8 keys (password file) */
#define MBEDTLS_PKCS12_C
#define MBEDTLS_CIPHER_MODE_CBC            /* PBES2 with AES-CBC */
#define MBEDTLS_ASN1_PARSE_C
#define MBEDTLS_ASN1_WRITE_C
#define MBEDTLS_OID_C
#define MBEDTLS_BASE64_C
#define MBEDTLS_PEM_PARSE_C

/**
 * @brief ---- X.509
 *        ---------------------------------------------------------------
 */
#define MBEDTLS_X509_USE_C
#define MBEDTLS_X509_CRT_PARSE_C
/**
 * @brief Needed to verify an RSA client's TLS 1.3 CertificateVerify
 *        (rsa_pss_rsae_*): without it Mbed TLS 3.6 passes no PSS options and
 *        the check fails with "handshake negotiation failed".
 *
 * PVACMS keys are RSA. Also lets certificates signed with RSASSA-PSS be read.
 */
#define MBEDTLS_X509_RSASSA_PSS_SUPPORT

/**
 * @brief ---- TLS 1.3 server only
 *        -------------------------------------------------
 */
#define MBEDTLS_SSL_TLS_C
#define MBEDTLS_SSL_SRV_C
#define MBEDTLS_SSL_PROTO_TLS1_3
#define MBEDTLS_SSL_TLS1_3_KEY_EXCHANGE_MODE_EPHEMERAL_ENABLED
#define MBEDTLS_SSL_KEEP_PEER_CERTIFICATE  /* the client's identity after the handshake */
#define MBEDTLS_SSL_KEYING_MATERIAL_EXPORT
/* Not defined on purpose: TLS 1.2 (MBEDTLS_SSL_PROTO_TLS1_2), session
 * tickets, early data (0-RTT), PSK modes, SNI, renegotiation, debug,
 * file I/O (MBEDTLS_FS_IO), sockets (MBEDTLS_NET_C), threading (PARAS
 * serialises Mbed TLS calls itself). */

/**
 * @brief Records: full 16 KB in both directions (TLS records from PVXS may be
 *        full size; waveforms go out in full records).
 */
#define MBEDTLS_SSL_IN_CONTENT_LEN  16384
#define MBEDTLS_SSL_OUT_CONTENT_LEN 16384

/* Arm v8 cryptography extension, PARAS_MBEDTLS_ARMV8_CRYPTO (ZynqMP:
 * ZYNQMP_CRYPTO_EXT=y; given to the library and PARAS's sources alike, so
 * both see the same configuration): AES rounds and the GCM
 * multiply (PMULL) for the TLS records, SHA-256 for the handshake. Xilinx
 * WP512 measured AES-GCM-256 on the A53 at about 8 MB/s in plain C and
 * about 300 MB/s (encrypt) / 180 MB/s (decrypt) with the extension.
 * Bare metal cannot ask the CPU at run time (no getauxval), so the
 * extension is assumed present: every ZynqMP A53 and QEMU's cortex-a53
 * have it. Plain C otherwise. */
#if defined(__aarch64__) && defined(PARAS_MBEDTLS_ARMV8_CRYPTO)
#define MBEDTLS_AESCE_C
#if defined(__linux__)
#define MBEDTLS_SHA256_USE_ARMV8_A_CRYPTO_IF_PRESENT
#else
#define MBEDTLS_SHA256_USE_ARMV8_A_CRYPTO_ONLY
#endif
#endif

/* Diagnosis build (make PARAS_MBEDTLS_DEBUG=y). */
#if defined(PARAS_MBEDTLS_DEBUG)
#define MBEDTLS_DEBUG_C
#endif

#endif /* PARAS_MBEDTLS_CONFIG_H */
