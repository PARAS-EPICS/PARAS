// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file EpicsSemanticsTest.cpp
 * @brief EPICS IOC semantics:
 *  1. Initialization order: RSET init, DSET init(0), pass 0 for every
 *     record, pass 1 (+ device initRecord) for every record, DSET init(1).
 *  2. Forward links: passive targets processed, non-passive skipped, loops
 *     broken, PUT follows FLNK, monitors published for forwarded records.
 *  3. Invalid forward links rejected with nothing left loaded.
 *  4. SCAN "I/O Intr": get_ioint_info binding, scanIoRequest and the ISR
 *     variant; refused by device support without interrupt support.
 *  5. SCAN "Event" with EVNT and postEvent().
 *  6. SCAN parsing is strict and locale independent.
 *  7. A failing DSET init(0) aborts loading.
 *
 * Uses its own record and device support (registered here), so it does not
 * depend on the Soft Channel implementations.
 */
#include "PARASIOC.h"
#include "AiRecordSupport.h"
#include "OutputRecordSupport.h"
#include "DeviceSupport.h"
#include "DeviceSupportRegistry.h"
#include "RecordSupportRegistry.h"
#include "IoScan.h"
#include "PVDatabase.h"
#include "PVRecord.h"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <clocale>
#include <cstdio>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// ---- Shared trace ------------------------------------------------------------
static std::mutex g_mutex;
static std::vector<std::string> g_trace;
static std::map<std::string, int> g_reads;

/** @brief Remember a trace entry (record and device support calls). */
static void trace(const std::string& entry)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    g_trace.push_back(entry);
}
/** @brief How many reads record `name` made. */
static int reads(const std::string& name)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_reads[name];
}
/** @brief Clear the trace. */
static void resetTrace()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    g_trace.clear();
    g_reads.clear();
}
/**
 * @brief The position of `entry` in the trace (or the trace size when absent).
 */
static std::size_t indexOf(const std::string& entry)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return static_cast<std::size_t>(
        std::find(g_trace.begin(), g_trace.end(), entry) - g_trace.begin());
}
/** @brief The number of trace entries. */
static std::size_t traceSize()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_trace.size();
}

// ---- Test record and device support --------------------------------------------
/** @brief ai record support that traces its calls. */
class TracingAiSupport : public AiRecordSupport
{
public:
    long init() override { trace("rset.init"); return 0; }
    long initRecord(PVRecord& record, int pass) override
    {
        trace("pass" + std::to_string(pass) + " " + record.name);
        return 0;
    }
};

/** @brief A device support that traces init, read and write calls. */
class TestDevice : public DeviceSupport
{
public:
    explicit TestDevice(const char* label, bool interrupts, long init0Status = 0)
        : label_(label), interrupts_(interrupts), init0Status_(init0Status), list("test interrupt") {}

    long init(int after) override
    {
        trace(label_ + ".init" + std::to_string(after));
        return after == 0 ? init0Status_ : 0;
    }
    long initRecord(PVRecord& record, void*) override
    {
        trace(label_ + ".initRecord " + record.name);
        return 0;
    }
    long read(PVRecord& record, void*) override
    {
        int count;
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            count = ++g_reads[record.name];
        }
        record.value.setFloat64("value", count);
        return 0;
    }
    long write(PVRecord&, void*) override { return 0; }
    bool usesPrivateData() const override { return false; }
    long getIoIntInfo(int cmd, PVRecord&, void*, paras::IoScanList*& out) override
    {
        if(!interrupts_) { out = 0; return -1; }
        out = cmd == 0 ? &list : 0;
        return 0;
    }

    std::string label_;
    bool interrupts_;
    long init0Status_;
    paras::IoScanList list;
};

static TracingAiSupport g_aiSupport;
static TestDevice g_device("dev", true);
static TestDevice g_plainDevice("plain", false);

// ---- Helpers ----------------------------------------------------------------------
static DBRecordDef record(const std::string& name, const std::string& dtyp = "Test Dev")
{
    DBRecordDef def;
    def.type = "ai";
    def.name = name;
    def.fields["DTYP"] = dtyp;
    def.fields["VAL"] = "0";
    return def;
}
/** @brief `def` with field `field` set to `value`. */
static DBRecordDef with(DBRecordDef def, const std::string& field, const std::string& value)
{
    def.fields[field] = value;
    return def;
}
/**
 * @brief Poll `condition` until it is true or the time is up.
 *
 * @return true when it became true
 */
static bool waitFor(const std::function<bool()>& condition)
{
    for(int i = 0; i < 2000; ++i)
    {
        if(condition()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return condition();
}
/** @brief The value of record `name` as a double. */
static double valueOf(PARASIOC& ioc, const std::string& name)
{
    PVSnapshot snapshot;
    assert(ioc.get(name, snapshot));
    const PVValue::Node* node = snapshot.value.find("value");
    assert(node != 0);
    return node->float64Value;
}

// ---- 1. Initialization order ----
/** @brief Checks: init order. */
static void testInitOrder()
{
    resetTrace();
    PVDatabase db;
    PARASIOC ioc(db);
    std::vector<DBRecordDef> defs;
    defs.push_back(with(record("A"), "FLNK", "B"));
    defs.push_back(record("B"));
    defs.push_back(record("C", "Plain"));
    assert(ioc.loadRecords(defs));

    const std::size_t rset = indexOf("rset.init");
    const std::size_t init0 = indexOf("dev.init0");
    const std::size_t init1 = indexOf("dev.init1");
    assert(rset < traceSize() && init0 < traceSize() && init1 < traceSize());
    assert(indexOf("plain.init0") < traceSize() && indexOf("plain.init1") < traceSize());

    const char* names[] = { "A", "B", "C" };
    std::size_t lastPass0 = 0, firstPass1 = traceSize(), lastDeviceInit = 0;
    for(const char* n : names)
    {
        const std::string name(n);
        lastPass0 = std::max(lastPass0, indexOf("pass0 " + name));
        firstPass1 = std::min(firstPass1, indexOf("pass1 " + name));
        const std::size_t dev = std::min(indexOf("dev.initRecord " + name),
                                         indexOf("plain.initRecord " + name));
        assert(dev < traceSize());
        assert(indexOf("pass1 " + name) < dev);          // record pass 1, then device
        lastDeviceInit = std::max(lastDeviceInit, dev);
    }
    assert(rset < init0 && init0 < indexOf("pass0 A"));  // support init before records
    assert(lastPass0 < firstPass1);                      // pass 0 for all, then pass 1
    assert(lastDeviceInit < init1);                      // init(1) after every record

    // A second load does not repeat RSET init or DSET init.
    resetTrace();
    std::vector<DBRecordDef> more(1, record("D"));
    assert(ioc.loadRecords(more));
    assert(indexOf("rset.init") == traceSize() && indexOf("dev.init0") == traceSize());
    std::puts("  init order: RSET init, DSET init(0), pass 0 x3, pass 1 x3, DSET init(1)");
}

// ---- 2. Forward links ----
/** @brief Checks: forward links. */
static void testForwardLinks()
{
    resetTrace();
    PVDatabase db;
    PARASIOC ioc(db);
    std::mutex publishedMutex;
    std::vector<std::string> published;
    ioc.setMonitorPublisher([&](const std::string& name, const TypeDef&, const PVValue&, uint64_t)
    {
        std::lock_guard<std::mutex> lock(publishedMutex);
        published.push_back(name);
    });

    std::vector<DBRecordDef> defs;
    defs.push_back(with(record("A"), "FLNK", "B"));
    defs.push_back(with(record("B"), "FLNK", "C"));
    defs.push_back(with(record("C"), "SCAN", "10 second"));      // not Passive
    defs.push_back(with(record("D"), "FLNK", "E"));
    defs.push_back(with(record("E"), "FLNK", "D"));              // loop
    defs.push_back(with(record("F"), "FLNK", "F"));              // self
    defs.push_back(with(record("G"), "FLNK", "B.PROC NPP"));     // EPICS form
    assert(ioc.loadRecords(defs));

    assert(ioc.processRecord("A"));
    assert(reads("A") == 1 && reads("B") == 1 && reads("C") == 0);
    {
        std::lock_guard<std::mutex> lock(publishedMutex);
        assert(published.size() == 2 && published[0] == "A" && published[1] == "B");
    }

    assert(ioc.processRecord("D"));
    assert(reads("D") == 1 && reads("E") == 1);                 // once each, then stops
    assert(ioc.processRecord("F"));
    assert(reads("F") == 1);
    assert(ioc.processRecord("G"));
    assert(reads("G") == 1 && reads("B") == 2);

    PVValue value;
    assert(value.setFloat64("value", 42.0));
    assert(ioc.put("A", value));
    assert(reads("A") == 2 && reads("B") == 3);                 // PUT follows FLNK
    std::puts("  forward links: passive targets, non-passive skipped, loops broken, PUT");
}

// ---- 3. Invalid forward links ----
/** @brief Checks: invalid forward links. */
static void testInvalidForwardLinks()
{
    const char* bad[] = { "MISSING", "B CA", "B.VAL", "B XYZ" };
    for(const char* link : bad)
    {
        PVDatabase db;
        PARASIOC ioc(db);
        std::vector<DBRecordDef> defs;
        defs.push_back(with(record("A"), "FLNK", link));
        defs.push_back(record("B"));
        assert(!ioc.loadRecords(defs));
        assert(ioc.listRecordNames().empty());                   // nothing half-loaded
    }
    std::puts("  invalid FLNK rejected: missing target, CA, field other than PROC, bad modifier");
}

// ---- 4. I/O Intr ----
/** @brief Checks: I/O intr. */
static void testIoIntr()
{
    resetTrace();
    {
        PVDatabase db;
        PARASIOC ioc(db);
        std::vector<DBRecordDef> defs;
        defs.push_back(with(with(record("I"), "SCAN", "I/O Intr"), "FLNK", "J"));
        defs.push_back(record("J"));
        assert(ioc.loadRecords(defs));
        assert(ioc.startScanner());

        paras::scanIoRequest(&g_device.list);
        assert(waitFor([] { return reads("I") == 1 && reads("J") == 1; }));
        assert(valueOf(ioc, "I") == 1.0);

        paras::scanIoRequestFromIsr(&g_device.list);
        assert(waitFor([] { return reads("I") == 2; }));
        ioc.stopScanner();
    }
    // The IOC is gone; its service detached the device's list.
    paras::scanIoRequest(&g_device.list);

    PVDatabase db;
    PARASIOC ioc(db);
    std::vector<DBRecordDef> defs(1, with(record("K", "Plain"), "SCAN", "I/O Intr"));
    assert(!ioc.loadRecords(defs));                               // no get_ioint_info
    {
        // A request made before the scan task first waits (an interrupt during
        // start-up, whose wake-up an RTOS may drop then) is served at start,
        // without waiting for another one.
        // Here: before the records are even loaded, so no event is attached
        // and the request can only set the list's pending flag.
        resetTrace();
        paras::scanIoRequestFromIsr(&g_device.list);
        PVDatabase db2;
        PARASIOC ioc2(db2);
        std::vector<DBRecordDef> d2(1, with(record("I"), "SCAN", "I/O Intr"));
        assert(ioc2.loadRecords(d2));
        assert(ioc2.startScanner());
        assert(waitFor([] { return reads("I") == 1; }));
        ioc2.stopScanner();
    }
    {
        // PRIO: records of different priority on one I/O-scan list are each
        // processed (by their own priority's task) for a single request; a bad
        // PRIO is refused.
        resetTrace();
        PVDatabase db3;
        PARASIOC ioc3(db3);
        std::vector<DBRecordDef> d3;
        d3.push_back(with(with(record("IH"), "SCAN", "I/O Intr"), "PRIO", "HIGH"));
        d3.push_back(with(with(record("IM"), "SCAN", "I/O Intr"), "PRIO", "MEDIUM"));
        d3.push_back(with(record("IL"), "SCAN", "I/O Intr"));
        assert(ioc3.loadRecords(d3));
        assert(ioc3.startScanner());
        paras::scanIoRequest(&g_device.list);
        assert(waitFor([] { return reads("IH") >= 1 && reads("IM") >= 1 && reads("IL") >= 1; }));
        ioc3.stopScanner();
        PVDatabase db4;
        PARASIOC ioc4(db4);
        std::vector<DBRecordDef> d4(1, with(with(record("IX"), "SCAN", "I/O Intr"), "PRIO", "URGENT"));
        assert(!ioc4.loadRecords(d4));
    }
    std::puts("  I/O Intr: PRIO LOW/MEDIUM/HIGH on one list, each served; bad PRIO refused");
    std::puts("  I/O Intr: scanIoRequest and ISR variant process records; a request before start is served; "
              "refused without support");
}

// ---- 5. Event scanning ----
/** @brief Checks: events. */
static void testEvents()
{
    resetTrace();
    PVDatabase db;
    PARASIOC ioc(db);
    std::vector<DBRecordDef> defs;
    defs.push_back(with(with(record("E1"), "SCAN", "Event"), "EVNT", "trig"));
    defs.push_back(with(with(record("E2"), "SCAN", "Event"), "EVNT", " trig "));
    defs.push_back(with(with(record("E3"), "SCAN", "Event"), "EVNT", "other"));
    assert(ioc.loadRecords(defs));
    assert(ioc.startScanner());

    assert(ioc.postEvent("trig"));
    assert(waitFor([] { return reads("E1") == 1 && reads("E2") == 1; }));
    assert(reads("E3") == 0);
    assert(!ioc.postEvent("nobody"));
    ioc.stopScanner();

    PVDatabase db2;
    PARASIOC ioc2(db2);
    std::vector<DBRecordDef> noEvnt(1, with(record("E4"), "SCAN", "Event"));
    assert(!ioc2.loadRecords(noEvnt));
    std::puts("  Event: postEvent processes every listener; EVNT required");
}

// ---- 6. SCAN parsing ----
/** @brief Checks: scan parsing. */
static void testScanParsing()
{
    struct Case { const char* scan; bool ok; unsigned ms; PARASRecordInstance::ScanMode mode; };
    const Case cases[] = {
        { ".5 second", true, 500, PARASRecordInstance::ScanPeriodic },
        { "1 second", true, 1000, PARASRecordInstance::ScanPeriodic },
        { "100 ms", true, 100, PARASRecordInstance::ScanPeriodic },
        { "Passive", true, 0, PARASRecordInstance::ScanPassive },
        { "i/o  intr", true, 0, PARASRecordInstance::ScanIoIntr },
        { "0x10 second", false, 0, PARASRecordInstance::ScanPassive },
        { "inf second", false, 0, PARASRecordInstance::ScanPassive },
        { "1 parsec", false, 0, PARASRecordInstance::ScanPassive },
        { "-1 second", false, 0, PARASRecordInstance::ScanPassive },
    };
    const bool german = std::setlocale(LC_ALL, "de_DE.UTF-8") != 0;
    PVDatabase db;
    PARASIOC ioc(db);
    for(const Case& c : cases)
    {
        PARASRecordInstance instance;
        const bool ok = ioc.initializeRecord(with(record("S"), "SCAN", c.scan), instance);
        assert(ok == c.ok);
        if(ok)
        {
            assert(instance.scanMode == c.mode);
            assert(instance.scanPeriodMs == c.ms);
        }
    }
    std::setlocale(LC_ALL, "C");
    std::printf("  SCAN parsing strict%s\n", german ? " (also checked under de_DE)" : "");
}

// ---- 7. Failing DSET init(0) ----
/** @brief Checks: failing dset init. */
static void testFailingDsetInit()
{
    static TestDevice failing("failing", false, -1);
    assert(DeviceSupportRegistry::registerSupport("ai", "Failing", &failing));
    PVDatabase db;
    PARASIOC ioc(db);
    std::vector<DBRecordDef> defs(1, record("Z"));
    assert(!ioc.loadRecords(defs));
    assert(ioc.listRecordNames().empty());
    assert(DeviceSupportRegistry::unregisterSupport("ai", "Failing"));
    std::puts("  a failing DSET init(0) aborts loading");
}

// ---- 8. A refused write says why (DeviceSupport::writeError) ----
/** @brief A device support that refuses every write, with a reason. */
class RefusingDevice : public DeviceSupport
{
public:
    long initRecord(PVRecord&, void*) override { return 0; }
    long write(PVRecord& record, void*) override
    {
        const PVValue::Node* v = record.value.find("value");
        return v != 0 && v->float64Value > 10.0 ? -1 : 0;
    }
    std::string writeError(void*) const override { return "above 10: not now"; }
    bool usesPrivateData() const override { return false; }
};

/** @brief Checks: write error. */
static void testWriteError()
{
    static OutputRecordSupport aoSupport("ao");
    static RefusingDevice refusing;
    static TestDevice silent("silent", false);
    assert(RecordSupportRegistry::registerSupport("ao", &aoSupport));
    assert(DeviceSupportRegistry::registerSupport("ao", "Refusing", &refusing));
    assert(DeviceSupportRegistry::registerSupport("ao", "Silent", &silent));
    PVDatabase db;
    PARASIOC ioc(db);
    std::vector<DBRecordDef> defs;
    DBRecordDef def = record("OUT", "Refusing");
    def.type = "ao";
    defs.push_back(def);
    def = record("OUT2", "Silent");
    def.type = "ao";
    defs.push_back(def);
    assert(ioc.loadRecords(defs));
    PVValue value;
    assert(value.setFloat64("value", 5.0));
    std::string error;
    assert(ioc.put("OUT", value, error) && error.empty());
    assert(value.setFloat64("value", 50.0));
    assert(!ioc.put("OUT", value, error) && error == "above 10: not now");
    assert(valueOf(ioc, "OUT") == 5.0);                          // the value is kept
    IProcessVariable& service = ioc;                              // through the interface
    error.clear();
    assert(!service.put("OUT", value, error) && error == "above 10: not now");
    assert(!service.put("OUT", value));                           // the old form still refuses
    std::puts("  writeError: a refused PUT carries the device's reason; the value is kept");
}

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    assert(RecordSupportRegistry::registerSupport("ai", &g_aiSupport));
    assert(DeviceSupportRegistry::registerSupport("ai", "Test Dev", &g_device));
    assert(DeviceSupportRegistry::registerSupport("ai", "Plain", &g_plainDevice));

    testInitOrder();
    testForwardLinks();
    testInvalidForwardLinks();
    testIoIntr();
    testEvents();
    testScanParsing();
    testFailingDsetInit();
    testWriteError();

    std::puts("EpicsSemanticsTest: PASS (init order, FLNK, I/O Intr, Event, SCAN parsing, DSET init, write errors)");
    return 0;
}
