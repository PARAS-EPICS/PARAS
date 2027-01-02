// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file AccessSecurityTest.cpp
 * @brief Access security (IOC/AccessSecurity.h): the .acf grammar and its
 *        errors, rule matching by level, user and host, DEFAULT, and the IOC's
 *        access() for records (ASG field), aliases and group PVs.
 */
#include "AccessSecurity.h"
#include "DBRecord.h"
#include "DeviceSupportDBD.h"
#include "PARASIOC.h"
#include "PARASRegisterRecordDeviceDriver.h"
#include "PVDatabase.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace paras::as;

static int g_checks = 0, g_failures = 0;
#define CHECK(c) do { ++g_checks; if(!(c)) { ++g_failures; \
    std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while(0)

static bool parses(const std::string& text, std::string* error = 0)
{
    Config c;
    std::string e;
    const bool ok = c.parse(text, e);
    if(error)
        *error = e;
    return ok;
}

static const char* const kAcf =
    "# operators write setpoints from the consoles; everyone reads\n"
    "UAG(ops) { alice, \"bob\" }\n"
    "UAG(experts) { carol }\n"
    "HAG(console) { OPI1, opi2 }\n"
    "ASG(DEFAULT) {\n"
    "    RULE(1, READ)\n"
    "}\n"
    "ASG(MAGNETS) {\n"
    "    RULE(1, READ)\n"
    "    RULE(0, WRITE, TRAPWRITE) { UAG(ops) HAG(console) }\n"
    "    RULE(1, WRITE) { UAG(experts) }\n"
    "}\n"
    "ASG(LOCKED) { RULE(1, NONE) }\n"
    "ASG(DYNAMIC) {\n"
    "    INPA(\"LI:MODE\")\n"
    "    RULE(1, WRITE) { UAG(ops) CALC(\"A=1\") }\n"
    "}\n";

/** @brief Checks: the .acf grammar (what parses and what is refused). */
static void grammar()
{
    std::string e;
    CHECK(parses(""));
    CHECK(parses("UAG(a) {}\nHAG(b) { h }\nASG(X) { RULE(0, NONE) }"));
    CHECK(parses("ASG(X) { RULE(1, RPC) { } }"));
    CHECK(!parses("ASG(X) { RULE(0, WRITE) { UAG(nobody) } }", &e) && e.find("UAG(nobody) is not defined") != std::string::npos);
    CHECK(!parses("ASG(X) { RULE(0, MAYBE) }", &e) && e.find("MAYBE") != std::string::npos);
    CHECK(!parses("ASG(X) { RULE(x, READ) }", &e));
    CHECK(!parses("ASG(X) { RULE(0, READ, LOUD) }", &e));
    CHECK(!parses("ASG(X) { RULE(0, READ) ", &e) && e.find("missing '}'") != std::string::npos);
    CHECK(!parses("UAG(a) { x y }", &e));                 // comma missing
    CHECK(!parses("FOO(a) {}", &e) && e.find("line 1") == 0);
    CHECK(!parses("\n\nUAG(a) { \"open", &e) && e.find("line 3") == 0);
    Config c;
    std::vector<std::string> warnings;
    CHECK(c.parse(kAcf, e, &warnings));
    CHECK(warnings.size() == 3);                        // INPA, TRAPWRITE, CALC
    CHECK(c.report().find("ASG(MAGNETS)") != std::string::npos);
}

/** @brief Checks: rule evaluation (levels, UAG and HAG, access granted). */
static void rules()
{
    Config c;
    std::string e;
    CHECK(c.parse(kAcf, e));
    /* Everyone reads DEFAULT; an unknown or empty group is DEFAULT. */
    CHECK(c.access("", 0, "mallory", "anywhere") == ACCESS_READ);
    CHECK(c.access("NO_SUCH_GROUP", 1, "", "") == ACCESS_READ);
    /* MAGNETS: ops on a console write VAL (level 0) but not level-1 fields. */
    CHECK(c.access("MAGNETS", 0, "alice", "opi1") == ACCESS_WRITE);
    CHECK(c.access("MAGNETS", 0, "bob", "OPI2") == ACCESS_WRITE);   // host names: any case
    CHECK(c.access("MAGNETS", 1, "alice", "opi1") == ACCESS_READ);
    CHECK(c.access("MAGNETS", 0, "alice", "laptop") == ACCESS_READ); // not on a console
    CHECK(c.access("MAGNETS", 0, "Alice", "opi1") == ACCESS_READ);  // user names: exact
    CHECK(c.access("MAGNETS", 1, "carol", "laptop") == ACCESS_WRITE);
    CHECK(c.access("LOCKED", 0, "alice", "opi1") == ACCESS_NONE);
    /* A CALC rule never applies (inputs not implemented). */
    CHECK(c.access("DYNAMIC", 0, "alice", "opi1") == ACCESS_NONE);
    /* No ASG(DEFAULT) in the file: an empty one, no access. */
    Config d;
    CHECK(d.parse("ASG(OPEN) { RULE(1, WRITE) }", e));
    CHECK(d.access("", 0, "alice", "opi1") == ACCESS_NONE);
    CHECK(d.access("OPEN", 1, "", "") == ACCESS_WRITE);
    CHECK(fieldLevel("VAL") == 0 && fieldLevel("") == 0 && fieldLevel("HOPR") == 1);
}

/** @brief A record definition of `type` and `name` with the fields given. */
static DBRecordDef rec(const std::string& type, const std::string& name, const std::string& asg)
{
    DBRecordDef d;
    d.type = type;
    d.name = name;
    if(!asg.empty())
        d.fields["ASG"] = asg;
    return d;
}

/**
 * @brief Checks: access security through the IOC (records' ASG fields, aliases,
 *        group PVs).
 */
static void ioc()
{
    PVDatabase database;
    PARASIOC ioc(database);
    std::vector<DBRecordDef> defs;
    defs.push_back(rec("ao", "AS:MAG", "MAGNETS"));
    defs.back().aliases.push_back("AS:MAG_ALIAS");
    defs.push_back(rec("ai", "AS:PLAIN", ""));
    defs.push_back(rec("ai", "AS:LOCKED", "LOCKED"));
    defs.back().info["Q:group"] = "{\"AS:GRP\": {\"a\": {\"+channel\": \"VAL\"}}}";
    defs.push_back(rec("ao", "AS:MAG2", "MAGNETS"));
    defs.back().info["Q:group"] = "{\"AS:GRP\": {\"b\": {\"+channel\": \"VAL\"}}}";
    CHECK(ioc.loadRecords(defs));

    AccessSecurity& as = AccessSecurity::instance();
    /* Off: everything allowed. */
    as.install(std::shared_ptr<const Config>());
    CHECK(ioc.access("AS:LOCKED", "VAL", "", "") == ACCESS_RPC);

    std::shared_ptr<Config> c(new Config());
    std::string e;
    CHECK(c->parse(kAcf, e));
    as.install(c);
    CHECK(ioc.access("AS:MAG", "VAL", "alice", "opi1") == ACCESS_WRITE);
    CHECK(ioc.access("AS:MAG", "HOPR", "alice", "opi1") == ACCESS_READ);
    CHECK(ioc.access("AS:MAG_ALIAS", "VAL", "alice", "opi1") == ACCESS_WRITE);  // alias: its record's ASG
    CHECK(ioc.access("AS:PLAIN", "VAL", "alice", "opi1") == ACCESS_READ);       // DEFAULT
    CHECK(ioc.access("AS:LOCKED", "VAL", "carol", "x") == ACCESS_NONE);
    CHECK(ioc.access("AS:NOSUCH", "VAL", "carol", "x") == ACCESS_NONE);
    /* A group PV: the lowest of its members (AS:LOCKED gives none). */
    CHECK(ioc.access("AS:GRP", "VAL", "alice", "opi1") == ACCESS_NONE);
    as.install(std::shared_ptr<const Config>());
}

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    if(!PARAS_registerRecordDeviceDriver() || !PARAS_loadDeviceSupportDBD(PARAS_DEFAULT_DBD))
    {
        std::printf("AccessSecurityTest: FAIL (registration)\n");
        return 1;
    }
    grammar();
    rules();
    ioc();
    if(g_failures)
    {
        std::printf("AccessSecurityTest: FAIL (%d of %d checks)\n", g_failures, g_checks);
        return 1;
    }
    std::printf("AccessSecurityTest: PASS (%d checks: .acf grammar and errors, rule levels, UAG/HAG, "
                "DEFAULT, CALC/INP/TRAPWRITE accepted, IOC access by ASG field, alias and group PV)\n", g_checks);
    return 0;
}
