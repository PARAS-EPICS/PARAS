/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file SpvaBuild.h
 * @brief PARAS_PROTO_SPVA for sources that are also compiled outside the main
 *        Makefile (tests, IDE projects): the generated paras_config.h when it
 *        is on the include path, otherwise SPVA is off.
 */
#ifndef PARAS_SPVA_BUILD_H_
#define PARAS_SPVA_BUILD_H_

#if defined(__has_include)
#  if __has_include("paras_config.h")
#    include "paras_config.h"
#  endif
#endif

#ifndef PARAS_PROTO_SPVA
#define PARAS_PROTO_SPVA 0
#endif

/* TLS backend: OpenSSL (default; certificate status over OCSP) or Mbed TLS
 * (-DPARAS_TLS_BACKEND_MBEDTLS: the boards, no certificate status). */
#ifndef PARAS_SPVA_STATUS
#  if defined(PARAS_TLS_BACKEND_MBEDTLS)
#    define PARAS_SPVA_STATUS 0
#  else
#    define PARAS_SPVA_STATUS PARAS_PROTO_SPVA
#  endif
#endif

/* Secure PVA in the PARAS client: the OpenSSL backend (the Mbed TLS build
 * is server only). */
#ifndef PARAS_SPVA_CLIENT
#  define PARAS_SPVA_CLIENT PARAS_SPVA_STATUS
#endif

#endif /* PARAS_SPVA_BUILD_H_ */
