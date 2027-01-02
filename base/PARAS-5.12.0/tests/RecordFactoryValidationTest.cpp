// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file RecordFactoryValidationTest.cpp
 * @brief PVRecordFactory input validation (2.3.1): bad numbers, booleans, field
 *        paths, schema conflicts and array literals are load errors, never
 *        exceptions; and PVDatabase::withRecords() releases its locks when the
 *        callback throws.
 */
#include "PVRecordFactory.h"
#include "PVDatabase.h"
#include "DBRecord.h"

#include <cstdio>
#include <stdexcept>
#include <string>

static int failures = 0;
#define CHECK(cond) do { if(!(cond)) { ++failures; \
    std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while(0)

/** @brief A record definition of `type` and `name` with the fields given. */
static DBRecordDef rec(const std::string& type)
{
    DBRecordDef d;
    d.type = type;
    d.name = "T:" + type;
    if(type == "structure")
        d.fields["DTYP"] = "Soft Channel";
    return d;
}

/** @brief Add field(path, type, value) to `d`. */
static void typed(DBRecordDef& d, const std::string& path, const std::string& type, const std::string& v)
{
    d.fields[path] = v;
    d.fieldTypes[path] = type;
}

static bool builds(const DBRecordDef& d, PVRecord* out = 0)
{
    PVRecord r;
    const bool ok = PVRecordFactory::create(d, r);   // must never throw
    if(ok && out) *out = std::move(r);
    return ok;
}

/** @brief Checks: numbers. */
static void testNumbers()
{
    DBRecordDef d = rec("ai");
    d.fields["VAL"] = "abc";
    CHECK(!builds(d));
    d.fields["VAL"] = "1.5e3";
    CHECK(builds(d));
    d.fields["PREC"] = "99999999999";
    CHECK(!builds(d));
    d.fields["PREC"] = "3";
    d.fields["HOPR"] = "10x";
    CHECK(!builds(d));
    d.fields["HOPR"] = "0x10";            // hex accepted
    CHECK(builds(d));
    DBRecordDef l = rec("longout");
    l.fields["VAL"] = "12.5";             // not an integer
    CHECK(!builds(l));

    DBRecordDef s = rec("structure");
    typed(s, "n", "int32", "x1");
    CHECK(!builds(s));
    s = rec("structure");
    typed(s, "n", "int64", "9223372036854775807");
    CHECK(builds(s));
    s = rec("structure");
    typed(s, "a", "double[]", "1, 2, oops");
    CHECK(!builds(s));
}

/** @brief Checks: booleans. */
static void testBooleans()
{
    const char* yes[] = { "1", "true", "TRUE", "Yes", "on" };
    const char* no[] = { "0", "false", "No", "OFF" };
    for(int i = 0; i < 5; ++i)
    {
        DBRecordDef s = rec("structure");
        typed(s, "b", "bool", yes[i]);
        PVRecord r;
        CHECK(builds(s, &r) && r.value.find("b")->boolValue);
    }
    for(int i = 0; i < 4; ++i)
    {
        DBRecordDef s = rec("structure");
        typed(s, "b", "bool", no[i]);
        PVRecord r;
        CHECK(builds(s, &r) && !r.value.find("b")->boolValue);
    }
    const char* bad[] = { "ture", "2", "", "y" };
    for(int i = 0; i < 4; ++i)
    {
        DBRecordDef s = rec("structure");
        typed(s, "b", "bool", bad[i]);
        CHECK(!builds(s));
    }
}

/** @brief Checks: paths. */
static void testPaths()
{
    const char* malformed[] = { "p[0.x", "p[a].x", "p[].x", "p[0]x.y", "p[0]", "1p", "p..x", "p.", "p-x" };
    for(int i = 0; i < 9; ++i)
    {
        DBRecordDef s = rec("structure");
        typed(s, malformed[i], "double", "1");
        CHECK(!builds(s));
    }
    DBRecordDef s = rec("structure");
    typed(s, "position", "double", "1");
    typed(s, "position.x", "double", "2");
    CHECK(!builds(s));                    // leaf and structure
    s = rec("structure");
    typed(s, "p[0].x", "double", "1");
    typed(s, "p.y", "double", "2");
    CHECK(!builds(s));                    // structure array and plain structure
    s = rec("structure");
    typed(s, "p[0].x", "double", "1");
    typed(s, "p[1].x", "int32", "2");
    CHECK(!builds(s));                    // element leaf types differ
    s = rec("structure");
    typed(s, "p[0].x", "double", "1");
    typed(s, "p[1].x", "double", "2");
    typed(s, "p[1].y", "int32", "3");
    typed(s, "a.b.c", "string", "deep");
    CHECK(builds(s));                     // consistent schema
}

/** @brief Checks: arrays. */
static void testArrays()
{
    DBRecordDef s = rec("structure");
    typed(s, "names", "string[]", "\"a,b\", c , \"say \\\"hi\\\"\"");
    PVRecord r;
    CHECK(builds(s, &r));
    const std::vector<std::string>& v = r.value.find("names")->stringArrayValue;
    CHECK(v.size() == 3 && v[0] == "a,b" && v[1] == "c" && v[2] == "say \"hi\"");
    s = rec("structure");
    typed(s, "names", "string[]", "\"open, c");
    CHECK(!builds(s));                    // unbalanced quote
    s = rec("structure");
    typed(s, "nums", "double[]", " 1, 2.5 ,3 ");
    CHECK(builds(s, &r) && r.value.find("nums")->doubleArrayValue.size() == 3);
    s = rec("structure");
    typed(s, "nums", "double[]", "");
    CHECK(builds(s, &r) && r.value.find("nums")->doubleArrayValue.empty());
}

/** @brief Checks: with records releases on throw. */
static void testWithRecordsReleasesOnThrow()
{
    PVDatabase db;
    for(int i = 0; i < 3; ++i)
    {
        PVRecord r;
        DBRecordDef d = rec("ai");
        d.name = std::string("L") + static_cast<char>('A' + i);
        CHECK(PVRecordFactory::create(d, r));
        CHECK(db.add(std::move(r)));
    }
    std::vector<std::string> names;
    names.push_back("LC");
    names.push_back("LA");
    names.push_back("LB");
    bool threw = false;
    try
    {
        db.withRecords(names, [](const std::vector<const PVRecord*>& rs)
        {
            if(rs[0] && rs[0]->name == "LC")
                throw std::runtime_error("callback failed");
        });
    }
    catch(const std::runtime_error&)
    {
        threw = true;
    }
    CHECK(threw);
    /* Every lock must have been released: these would block otherwise. */
    int seen = 0;
    for(size_t i = 0; i < names.size(); ++i)
        db.withRecord(names[i], [&](PVRecord&) { ++seen; });
    CHECK(seen == 3);
    bool again = false;
    db.withRecords(names, [&](const std::vector<const PVRecord*>& rs) { again = rs.size() == 3; });
    CHECK(again);
}

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    testNumbers();
    testBooleans();
    testPaths();
    testArrays();
    testWithRecordsReleasesOnThrow();
    if(failures)
    {
        std::printf("RecordFactoryValidationTest: FAIL (%d)\n", failures);
        return 1;
    }
    std::printf("RecordFactoryValidationTest: PASS (numbers, booleans, field paths, schema conflicts, array literals, withRecords on throw)\n");
    return 0;
}
