/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file SpvaConfig.h
 * @brief Server-side Secure PVA settings, read from the same environment
 *        variables as PVXS so one site configuration serves both:
 *
 *   EPICS_PVAS_TLS_KEYCHAIN       PKCS#12 file: this server's key, its
 *                                 certificate and the trust anchor(s).
 *                                 Unset or empty: TLS is off.
 *   EPICS_PVAS_TLS_KEYCHAIN_PWD_FILE
 *                                 file whose first line is the keychain
 *                                 password (default: no password)
 *   EPICS_PVAS_TLS_PORT           TLS listening port (default 5076)
 *   EPICS_PVAS_TLS_OPTIONS        space separated:
 *                                   client_cert=require   (default) a client
 *                                                         must present a
 *                                                         certificate
 *                                   client_cert=optional  a client without
 *                                                         one is "ca" or
 *                                                         "anonymous" over TLS
 *                                   no_revocation_check   use certificates
 *                                                         carrying a status
 *                                                         PV without watching
 *                                                         it
 *   EPICS_PVAS_TLS_STOP_IF_NO_CERT YES: the server does not start when TLS is
 *                                 configured but cannot be set up (default
 *                                 NO: it serves plain PVA only, with an error)
 *
 * Each EPICS_PVAS_TLS_* falls back to EPICS_PVA_TLS_* when unset, as in PVXS.
 *
 * Certificate status: a certificate carrying the SPvaCertStatusURI extension
 * is watched over the cert-status protocol (spec section 7;
 * CertStatusMonitor), unless no_revocation_check is given.
 *
 * Plain C++ (no OpenSSL) so the parsing is unit tested on its own.
 */
#ifndef PARAS_SPVA_CONFIG_H_
#define PARAS_SPVA_CONFIG_H_

#include <stdint.h>
#include <functional>
#include <string>
#include <vector>

namespace paras {
namespace spva {

constexpr uint16_t kDefaultTlsPort = 5076;

/**
 * @brief The server's Secure PVA settings, read from the EPICS_PVAS_TLS_*
 *        environment variables (readTlsServerConfig()).
 */
struct TlsServerConfig
{
    std::string keychain;          ///< empty: TLS off
    std::string passwordFile;
    uint16_t port = kDefaultTlsPort;
    bool requireClientCert = true;
    bool noRevocationCheck = false;
    bool stopIfNoCert = false;

    /**
     * @brief Problems found while reading (unknown option, bad port, ...).
     *
     * The settings above then hold their defaults for the bad entries.
     */
    std::vector<std::string> warnings;

    /**
     * @brief True when a keychain is set (EPICS_PVAS_TLS_KEYCHAIN): TLS is
     *        wanted.
     */
    bool enabled() const { return !keychain.empty(); }
};

/**
 * @brief Environment lookup: the value, or nullptr when the variable is unset.
 */
typedef std::function<const char*(const char*)> EnvLookup;

/** @brief Read the settings through `env` (tests pass their own table). */
TlsServerConfig readTlsServerConfig(const EnvLookup& env);

/** @brief The same from the process environment. */
TlsServerConfig readTlsServerConfig();

/**
 * @brief First line of a password file, without the line end.
 *
 * False when the file cannot be read.
 */
bool readPasswordFile(const std::string& path, std::string& password);

} // namespace spva
} // namespace paras

#endif /* PARAS_SPVA_CONFIG_H_ */
