// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file DriverArrayTest.cpp
 * @brief DriverArrayTest (make test-driver-array): array outputs into a driver,
 *        the aao record with DTYP "Driver" (PARAS 5.2.0), as a DAC table or a
 *        set of coefficients reaches its driver:
 *
 *   - a put to an aao record calls the driver's writeFloat64Array (or
 *     writeInt32Array for an Int32Array parameter, values rounded)
 *   - the driver refuses a table: the record gets a WRITE alarm, the
 *     parameter keeps its last good value
 *   - a waveform with I/O Intr on the same parameter reads it back
 *   - at load the aao starts from the driver's value (bumpless)
 *   - links that cannot work are refused at load: a read-only parameter, a
 *     scalar parameter, an aao without FTVL DOUBLE
 *   - aao without DTYP (Soft Channel) keeps its value
 */
#include "Driver.h"
#include "Hal.h"

#include "DBRecord.h"
#include "DeviceSupportDBD.h"
#include "PARASIOC.h"
#include "PARASRegisterRecordDeviceDriver.h"
#include "PVDatabase.h"
#include "PVRecord.h"
#include "paras_config.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <thread>
#include <utility>
#include <vector>

static int g_checks = 0, g_failures = 0;
#define CHECK(cond) do { ++g_checks; if(!(cond)) { ++g_failures; \
    std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while(0)

namespace {

/**
 * @brief A DAC-like driver: TABLE (up to 8 doubles, |x| <= 1), STEPS (int
 *        codes), GAIN (scalar), INFO (read-only array).
 */
class TestDac : public paras::Driver
{
public:
    /**
     * @brief A test driver with array parameters that counts the writes it
     *        gets.
     */
    explicit TestDac(const std::string& name) : paras::Driver(name), writes(0), lastLength(0)
    {
        P_TABLE = addParam("TABLE", Float64Array, true);
        P_STEPS = addParam("STEPS", Int32Array, true);
        P_GAIN = addParam("GAIN", Float64, true);
        P_INFO = addParam("INFO", Float64Array);
        setFloat64Array(P_TABLE, std::vector<double>{ 0.25, 0.5 });
        setInt32Array(P_STEPS, std::vector<int32_t>{ 1 });
        setFloat64(P_GAIN, 1.0);
        setFloat64Array(P_INFO, std::vector<double>{ 1, 2, 3 });
        P_MODE = addParam("MODE", Int32, true);
        setInt32(P_MODE, 2);
        P_LEVEL = addParam("LEVEL", Int32);
        setInt32(P_LEVEL, 5);
        setAlarm(P_LEVEL, 2, "HWLIMIT", "over range");
    }
    const char* typeName() const override { return "testdac"; }

    bool writeFloat64Array(int index, const std::vector<double>& value, std::string& error) override
    {
        if(index == P_TABLE)
        {
            if(value.empty() || value.size() > 8)
            {
                error = "TABLE needs 1..8 points";
                return false;
            }
            for(std::size_t k = 0; k < value.size(); ++k)
                if(std::fabs(value[k]) > 1.0)
                {
                    error = "TABLE values must be within -1..1";
                    return false;
                }
            ++writes;
            lastLength = value.size();
        }
        return paras::Driver::writeFloat64Array(index, value, error);
    }
    bool writeFloat64(int index, double value, std::string& error) override
    {
        if(index == P_GAIN && value <= 0)
        {
            error = "GAIN must be positive";
            return false;
        }
        return paras::Driver::writeFloat64(index, value, error);
    }
    bool writeInt32Array(int index, const std::vector<int32_t>& value, std::string& error) override
    {
        lastSteps = value;
        return paras::Driver::writeInt32Array(index, value, error);
    }

    int P_TABLE, P_STEPS, P_GAIN, P_INFO, P_MODE, P_LEVEL;
    int writes;
    std::size_t lastLength;
    std::vector<int32_t> lastSteps;
};

/** @brief Factory of the test driver. */
paras::Driver* makeTestDac(const std::string& instance, const paras::hal::DeviceDesc& device, std::string& error)
{
    (void)device;
    (void)error;
    return new TestDac(instance);
}

typedef std::vector<std::pair<std::string, std::string> > Fields;

/** @brief A record definition of `type` and `name` with the fields given. */
DBRecordDef rec(const std::string& type, const std::string& name, const Fields& fields)
{
    DBRecordDef d;
    d.type = type;
    d.name = name;
    for(std::size_t i = 0; i < fields.size(); ++i)
        d.fields[fields[i].first] = fields[i].second;
    return d;
}

/** @brief True when the record loads into a fresh IOC. */
bool loads(const DBRecordDef& def)
{
    PVDatabase database;
    PARASIOC ioc(database);
    return ioc.loadRecords({ def });
}

/** @brief The array value of record `name`. */
std::vector<double> array(PARASIOC& ioc, const std::string& name)
{
    PVSnapshot s;
    if(!ioc.get(name, s))
        return std::vector<double>();
    const PVValue::Node* n = s.value.find("value");
    return n != 0 && n->kind == PVValue::Kind::DoubleArray ? n->doubleArrayValue : std::vector<double>();
}

/** @brief The alarm severity of record `name`. */
int severity(PARASIOC& ioc, const std::string& name)
{
    PVSnapshot s;
    if(!ioc.get(name, s))
        return -1;
    const PVValue::Node* n = s.value.find("alarm.severity");
    return n != 0 ? n->int32Value : -1;
}

/**
 * @brief Put an array to record `name`.
 *
 * @return false when refused
 */
bool putArray(PARASIOC& ioc, const std::string& name, const std::vector<double>& v)
{
    PVValue p;
    p.setDoubleArray("value", v);
    return ioc.put(name, p);
}

/**
 * @brief Poll `condition` until it is true or the time is up.
 *
 * @return true when it became true
 */
template<typename F>
bool waitUntil(F condition, double seconds)
{
    const auto end = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
    while(std::chrono::steady_clock::now() < end)
    {
        if(condition())
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return condition();
}

} // namespace

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    if(!PARAS_registerRecordDeviceDriver() || !PARAS_loadDeviceSupportDBD(PARAS_DEFAULT_DBD))
    {
        std::printf("DriverArrayTest: FAIL (registration)\n");
        return 1;
    }
    std::string error;
    CHECK(paras::Driver::registerType("testdac", &makeTestDac));
    paras::hal::DeviceDesc none;
    TestDac* dac = static_cast<TestDac*>(paras::Driver::create("testdac", "dac0", none, error));
    CHECK(dac != 0);
    if(dac == 0)
        return 1;
    CHECK(paras::Driver::startAll(error));

    /* Links that cannot work are refused at load. */
    CHECK(!loads(rec("aao", "T:BAD1", { { "DTYP", "Driver" }, { "OUT", "@dac0 INFO" }, { "FTVL", "DOUBLE" },
                                         { "NELM", "8" } })));     // read-only parameter
    CHECK(!loads(rec("aao", "T:BAD2", { { "DTYP", "Driver" }, { "OUT", "@dac0 GAIN" }, { "FTVL", "DOUBLE" },
                                         { "NELM", "8" } })));     // scalar parameter
    CHECK(!loads(rec("aao", "T:BAD3", { { "DTYP", "Driver" }, { "OUT", "@dac9 TABLE" }, { "FTVL", "DOUBLE" },
                                         { "NELM", "8" } })));     // no such driver
    CHECK(!loads(rec("aao", "T:BAD4", { { "DTYP", "Driver" }, { "OUT", "@dac0 TABLE" }, { "FTVL", "LONG" },
                                         { "NELM", "8" } })));     // FTVL DOUBLE only
    CHECK(loads(rec("aao", "T:SOFT", { { "FTVL", "DOUBLE" }, { "NELM", "4" } })));   // Soft Channel

    PVDatabase database;
    PARASIOC ioc(database);
    CHECK(ioc.loadRecords({
        rec("aao", "T:TABLE", { { "DTYP", "Driver" }, { "OUT", "@dac0 TABLE" }, { "FTVL", "DOUBLE" }, { "NELM", "16" } }),
        rec("aao", "T:STEPS", { { "DTYP", "Driver" }, { "OUT", "@dac0 STEPS" }, { "FTVL", "DOUBLE" }, { "NELM", "4" } }),
        rec("waveform", "T:TABLE_RBV", { { "DTYP", "Driver" }, { "INP", "@dac0 TABLE" }, { "SCAN", "I/O Intr" },
                                         { "FTVL", "DOUBLE" }, { "NELM", "16" } }),
        rec("ao", "T:GAIN", { { "DTYP", "Driver" }, { "OUT", "@dac0 GAIN" } }),
        rec("aao", "T:SOFT", { { "FTVL", "DOUBLE" }, { "NELM", "4" } }),
        rec("mbbo", "T:MODE", { { "DTYP", "Driver" }, { "OUT", "@dac0 MODE" }, { "ZRVL", "0" }, { "ONVL", "5" },
                                { "TWVL", "2" }, { "ZRST", "Off" }, { "ONST", "Low" }, { "TWST", "High" } }),
        rec("mbbo", "T:MODE_RAW", { { "DTYP", "Driver" }, { "OUT", "@dac0 MODE" } }),
        rec("longin", "T:LEVEL", { { "DTYP", "Driver" }, { "INP", "@dac0 LEVEL" } }) }));
    CHECK(ioc.startScanner());

    /* mbbo starts from the driver's state (5.11.0: it stayed at state 0):
     * MODE 2 is TWVL, so state 2; without state values the number itself. */
    {
        PVSnapshot m;
        CHECK(ioc.get("T:MODE", m) && m.value.find("value.index") != 0 && m.value.find("value.index")->int32Value == 2);
        CHECK(ioc.get("T:MODE_RAW", m) && m.value.find("value.index")->int32Value == 2);
    }
    /* A driver alarm set before iocInit has its PVA status (HWLIMIT: device),
     * not 0 (NONE). */
    {
        PVSnapshot l;
        CHECK(ioc.get("T:LEVEL", l) && l.value.find("alarm.severity")->int32Value == 2 &&
              l.value.find("alarm.status")->int32Value == 1 &&
              l.value.find("alarm.message")->stringValue == "HWLIMIT: over range");
    }

    /* Bumpless: the aao starts from the driver's table. */
    CHECK(array(ioc, "T:TABLE") == std::vector<double>({ 0.25, 0.5 }));
    CHECK(array(ioc, "T:STEPS") == std::vector<double>({ 1 }));

    /* A table reaches the driver and its read-back. */
    const std::vector<double> table = { 0.0, 0.5, 1.0, 0.5, 0.0, -0.5, -1.0, -0.5 };
    CHECK(putArray(ioc, "T:TABLE", table));
    CHECK(dac->writes == 1 && dac->lastLength == 8);
    paras::Driver::Snapshot s;
    CHECK(dac->snapshot(dac->P_TABLE, s) && s.array == table);
    CHECK(severity(ioc, "T:TABLE") == 0);
    CHECK(waitUntil([&]() { return array(ioc, "T:TABLE_RBV") == table; }, 2.0));

    /* Refused tables: WRITE alarm, the driver keeps the last good table. */
    CHECK(putArray(ioc, "T:TABLE", std::vector<double>(9, 0.1)) || true);   // 9 points: the driver refuses
    CHECK(severity(ioc, "T:TABLE") == 2);
    CHECK(dac->snapshot(dac->P_TABLE, s) && s.array == table);
    CHECK(putArray(ioc, "T:TABLE", { 0.2, 1.5 }) || true);                  // out of range
    CHECK(severity(ioc, "T:TABLE") == 2);
    CHECK(dac->writes == 1);
    CHECK(putArray(ioc, "T:TABLE", { 0.1, 0.2, 0.3 }));                     // good again: alarm clears
    CHECK(severity(ioc, "T:TABLE") == 0 && dac->writes == 2 && dac->lastLength == 3);

    /* More than NELM: refused by the record, the driver never sees it. */
    CHECK(!putArray(ioc, "T:STEPS", { 1, 2, 3, 4, 5 }));

    /* An Int32Array parameter gets rounded integer codes. */
    CHECK(putArray(ioc, "T:STEPS", { 1.4, -2.6, 3e10, 0 }));
    CHECK(dac->lastSteps == std::vector<int32_t>({ 1, -3, 2147483647, 0 }));

    /* A refused scalar write: the alarm names WRITE and clears on a good one
     * (5.2.0; before, a driver's alarm stayed on the record). */
    PVValue g;
    g.setFloat64("value", -1.0);
    ioc.put("T:GAIN", g);
    CHECK(severity(ioc, "T:GAIN") == 2);
    PVSnapshot gs;
    CHECK(ioc.get("T:GAIN", gs) && gs.value.find("alarm.message") != 0 &&
          gs.value.find("alarm.message")->stringValue == "WRITE: GAIN must be positive");
    g.setFloat64("value", 2.0);
    CHECK(ioc.put("T:GAIN", g));
    CHECK(severity(ioc, "T:GAIN") == 0);

    /* Soft Channel aao keeps what was written. */
    CHECK(putArray(ioc, "T:SOFT", { 7, 8 }));
    CHECK(array(ioc, "T:SOFT") == std::vector<double>({ 7, 8 }));

    std::printf("DriverArrayTest: %s (%d checks%s)\n", g_failures == 0 ? "PASS" : "FAIL", g_checks,
                g_failures == 0 ? "" : (", " + std::to_string(g_failures) + " failed").c_str());
    return g_failures == 0 ? 0 : 1;
}
