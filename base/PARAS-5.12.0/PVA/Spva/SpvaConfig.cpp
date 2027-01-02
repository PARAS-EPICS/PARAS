// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file SpvaConfig.cpp
 * @brief Reading the Secure PVA server settings (see SpvaConfig.h).
 */
#include "SpvaConfig.h"

#include <cstdlib>
#include <cstdio>
#include <sstream>

namespace paras {
namespace spva {

namespace {

/**
 * @brief EPICS_PVAS_TLS_\<suffix>, else EPICS_PVA_TLS_\<suffix>; nullptr when
 *        neither is set.
 *
 * An empty value counts as set (it switches the setting off).
 */
const char* serverSetting(const EnvLookup& env, const std::string& suffix)
{
    const std::string server = "EPICS_PVAS_TLS_" + suffix;
    if(const char* value = env(server.c_str()))
        return value;
    const std::string common = "EPICS_PVA_TLS_" + suffix;
    return env(common.c_str());
}

/** @brief True for YES, yes, Yes, 1, TRUE or true. */
bool isYes(const std::string& text)
{
    return text == "YES" || text == "yes" || text == "Yes" || text == "1" ||
           text == "TRUE" || text == "true";
}

/** @brief True for NO, no, No, 0, FALSE or false. */
bool isNo(const std::string& text)
{
    return text == "NO" || text == "no" || text == "No" || text == "0" ||
           text == "FALSE" || text == "false";
}

/**
 * @brief EPICS_PVAS_TLS_OPTIONS: words separated by spaces:
 *        client_cert=require, client_cert=optional, no_revocation_check.
 *
 * Anything else is ignored with a warning.
 */
void readOptions(const std::string& text, TlsServerConfig& config)
{
    std::istringstream words(text);
    for(std::string word; words >> word;)
    {
        if(word == "client_cert=require")
            config.requireClientCert = true;
        else if(word == "client_cert=optional")
            config.requireClientCert = false;
        else if(word == "no_revocation_check")
            config.noRevocationCheck = true;
        else
            config.warnings.push_back("EPICS_PVAS_TLS_OPTIONS: '" + word +
                                      "' is not supported, ignored");
    }
}

} // namespace

/**
 * @brief The server's TLS settings from the environment: EPICS_PVAS_TLS_*
 *        first, then EPICS_PVA_TLS_* (keychain, password file, port, options,
 *        stop-if-no-certificate).
 *
 * Bad values give warnings and the defaults.
 */
TlsServerConfig readTlsServerConfig(const EnvLookup& env)
{
    TlsServerConfig config;

    if(const char* keychain = serverSetting(env, "KEYCHAIN"))
        config.keychain = keychain;
    if(const char* passwordFile = serverSetting(env, "KEYCHAIN_PWD_FILE"))
        config.passwordFile = passwordFile;

    if(const char* port = serverSetting(env, "PORT"))
    {
        char* end = nullptr;
        const long value = std::strtol(port, &end, 10);
        if(end != port && *end == '\0' && value > 0 && value < 65536)
            config.port = static_cast<uint16_t>(value);
        else
            config.warnings.push_back(std::string("EPICS_PVAS_TLS_PORT: '") + port +
                                      "' is not a port number, using 5076");
    }

    if(const char* options = serverSetting(env, "OPTIONS"))
        readOptions(options, config);

    if(const char* stop = serverSetting(env, "STOP_IF_NO_CERT"))
    {
        if(isYes(stop))
            config.stopIfNoCert = true;
        else if(!isNo(stop))
            config.warnings.push_back(std::string("EPICS_PVAS_TLS_STOP_IF_NO_CERT: '") + stop +
                                      "' is neither YES nor NO, using NO");
    }

    return config;
}

TlsServerConfig readTlsServerConfig()
{
    return readTlsServerConfig([](const char* name) -> const char* { return std::getenv(name); });
}

bool readPasswordFile(const std::string& path, std::string& password)
{
    password.clear();
    std::FILE* file = std::fopen(path.c_str(), "r");
    if(file == nullptr)
        return false;
    int c;
    while((c = std::fgetc(file)) != EOF && c != '\n' && c != '\r')
        password.push_back(static_cast<char>(c));
    std::fclose(file);
    return true;
}

} // namespace spva
} // namespace paras
