// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file SpvaConfigTest.cpp
 * @brief Secure PVA server settings (PVA/Spva/SpvaConfig): every branch of the
 *        environment reading, for MC/DC coverage.
 *
 * The TLS behaviour itself is tested end to end by tests/spva_test.py.
 */
#include "Spva/SpvaConfig.h"

#include <cstdio>
#include <map>
#include <string>

using namespace paras::spva;

static int failures = 0;
#define CHECK(cond) do { if(!(cond)) { ++failures; \
    std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while(0)

typedef std::map<std::string, std::string> Env;

/** @brief The TLS settings from the environment `env`. */
static TlsServerConfig read(const Env& env)
{
    return readTlsServerConfig([&env](const char* name) -> const char*
    {
        Env::const_iterator it = env.find(name);
        return it == env.end() ? nullptr : it->second.c_str();
    });
}

/** @brief True when a warning contains `text`. */
static bool warned(const TlsServerConfig& c, const std::string& text)
{
    for(std::size_t i = 0; i < c.warnings.size(); ++i)
        if(c.warnings[i].find(text) != std::string::npos)
            return true;
    return false;
}

/** @brief Checks: defaults. */
static void testDefaults()
{
    const TlsServerConfig c = read(Env());
    CHECK(!c.enabled());
    CHECK(c.keychain.empty() && c.passwordFile.empty());
    CHECK(c.port == 5076);
    CHECK(c.requireClientCert);
    CHECK(!c.noRevocationCheck);
    CHECK(!c.stopIfNoCert);
    CHECK(c.warnings.empty());
}

/** @brief Checks: server and common names. */
static void testServerAndCommonNames()
{
    /* EPICS_PVAS_TLS_* wins over EPICS_PVA_TLS_*. */
    Env env;
    env["EPICS_PVAS_TLS_KEYCHAIN"] = "/a/server.p12";
    env["EPICS_PVA_TLS_KEYCHAIN"] = "/a/client.p12";
    env["EPICS_PVA_TLS_KEYCHAIN_PWD_FILE"] = "/a/pwd";
    env["EPICS_PVA_TLS_PORT"] = "15076";
    TlsServerConfig c = read(env);
    CHECK(c.enabled());
    CHECK(c.keychain == "/a/server.p12");
    CHECK(c.passwordFile == "/a/pwd");          // falls back to the common name
    CHECK(c.port == 15076);

    /* Only the common name: used. */
    env.erase("EPICS_PVAS_TLS_KEYCHAIN");
    c = read(env);
    CHECK(c.keychain == "/a/client.p12");

    /* Server name set but empty: TLS off (does not fall back). */
    env["EPICS_PVAS_TLS_KEYCHAIN"] = "";
    c = read(env);
    CHECK(!c.enabled());
}

/** @brief Checks: port. */
static void testPort()
{
    const char* bad[] = { "", "abc", "0", "65536", "-5", "5076x", "99999999999999999999" };
    for(std::size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i)
    {
        Env env;
        env["EPICS_PVAS_TLS_PORT"] = bad[i];
        const TlsServerConfig c = read(env);
        CHECK(c.port == 5076);
        CHECK(warned(c, "is not a port number"));
    }
    Env env;
    env["EPICS_PVAS_TLS_PORT"] = "1";
    CHECK(read(env).port == 1);
    env["EPICS_PVAS_TLS_PORT"] = "65535";
    CHECK(read(env).port == 65535);
}

/** @brief Checks: options. */
static void testOptions()
{
    Env env;
    env["EPICS_PVAS_TLS_OPTIONS"] = "client_cert=optional";
    TlsServerConfig c = read(env);
    CHECK(!c.requireClientCert && !c.noRevocationCheck && c.warnings.empty());

    env["EPICS_PVAS_TLS_OPTIONS"] = "  no_revocation_check   client_cert=require ";
    c = read(env);
    CHECK(c.requireClientCert && c.noRevocationCheck && c.warnings.empty());

    /* Last one wins; unknown words are reported and ignored. */
    env["EPICS_PVAS_TLS_OPTIONS"] = "client_cert=require client_cert=optional on_expiration=fallback-to-tcp";
    c = read(env);
    CHECK(!c.requireClientCert);
    CHECK(c.warnings.size() == 1 && warned(c, "'on_expiration=fallback-to-tcp' is not supported"));

    env["EPICS_PVAS_TLS_OPTIONS"] = "";
    c = read(env);
    CHECK(c.requireClientCert && c.warnings.empty());

    env.erase("EPICS_PVAS_TLS_OPTIONS");
    env["EPICS_PVA_TLS_OPTIONS"] = "no_revocation_check";
    CHECK(read(env).noRevocationCheck);
}

/** @brief Checks: stop if no cert. */
static void testStopIfNoCert()
{
    const char* yes[] = { "YES", "yes", "Yes", "1", "TRUE", "true" };
    const char* no[] = { "NO", "no", "No", "0", "FALSE", "false" };
    for(std::size_t i = 0; i < sizeof(yes) / sizeof(yes[0]); ++i)
    {
        Env env;
        env["EPICS_PVAS_TLS_STOP_IF_NO_CERT"] = yes[i];
        const TlsServerConfig c = read(env);
        CHECK(c.stopIfNoCert && c.warnings.empty());
    }
    for(std::size_t i = 0; i < sizeof(no) / sizeof(no[0]); ++i)
    {
        Env env;
        env["EPICS_PVAS_TLS_STOP_IF_NO_CERT"] = no[i];
        const TlsServerConfig c = read(env);
        CHECK(!c.stopIfNoCert && c.warnings.empty());
    }
    Env env;
    env["EPICS_PVA_TLS_STOP_IF_NO_CERT"] = "maybe";
    const TlsServerConfig c = read(env);
    CHECK(!c.stopIfNoCert && warned(c, "is neither YES nor NO"));
}

/** @brief Checks: password file. */
static void testPasswordFile()
{
    const char* path = "spva_config_test.pwd";
    std::string password = "x";

    CHECK(!readPasswordFile("/nonexistent/dir/pwd", password));
    CHECK(password.empty());

    const char* contents[] = { "secret\n", "secret\r\nsecond line", "secret", "\n" };
    const char* expected[] = { "secret", "secret", "secret", "" };
    for(std::size_t i = 0; i < 4; ++i)
    {
        std::FILE* f = std::fopen(path, "w");
        std::fputs(contents[i], f);
        std::fclose(f);
        CHECK(readPasswordFile(path, password));
        CHECK(password == expected[i]);
    }
    std::remove(path);
}

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    testDefaults();
    testServerAndCommonNames();
    testPort();
    testOptions();
    testStopIfNoCert();
    testPasswordFile();
    if(failures != 0)
    {
        std::printf("SpvaConfigTest: FAIL (%d)\n", failures);
        return 1;
    }
    std::printf("SpvaConfigTest: PASS (environment names and fallbacks, port, options, "
                "STOP_IF_NO_CERT, password file)\n");
    return 0;
}
