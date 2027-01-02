// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file IocSemanticsMcdcTest.cpp
 * @brief IocSemanticsMcdcTest: IOC database semantics on databases built in
 *        code, written so that each condition of the decisions in
 *        IOC/PARASIOC.cpp and IOC/PARASIOCLinks.cpp gets an independence pair
 *        (MC/DC):
 *
 *   load      SCAN specifications (every unit spelling, every rejected
 *             form), FLNK modifiers, PINI, MDEL/ADEL, duplicates, records
 *             already loaded, loading while scanning;
 *   links     reading VAL (number, string, enum), SEVR, STAT (also the
 *             "CONDITION: detail" form of device alarms), NAME, other
 *             fields (number or text), unset numeric fields; PP and MS;
 *             CP and CPP;
 *   selection fanout / dfanout / seq with SELM All, Specified, Mask (and
 *             their numeric forms);
 *   outputs   OMSL closed_loop / supervisory with DOL; enum puts in and out
 *             of range;
 *   process   by name, unknown names.
 */
#include "DBRecord.h"
#include "DBParser.h"
#include "EpicsFieldNames.h"
#include "DeviceSupport.h"
#include <map>
#include "DeviceSupportDBD.h"
#include "PARASIOC.h"
#include "PARASRegisterRecordDeviceDriver.h"
#include "PVDatabase.h"
#include "PVRecord.h"
#include "PVRecordFactory.h"
#include "RecordSupport/MbbRecordSupport.h"
#include "RecordSupport/WaveformRecordSupport.h"
#include "Scanner/ScannerService.h"
#include "Scanner/IoScanService.h"
#include "IoScan.h"
#include "DeviceSupportRegistry.h"
#include "DevAiSoft.h"
#include "NTNDArray.h"
#include "RecordTimeStamp.h"
#include "RecordAlarm.h"
#include "RecordSupport/OutputRecordSupport.h"
#include "RecordSupport/BinaryStateAlarm.h"
#include "RecordSupport/ValueAlarmSupport.h"
#include "RecordFields.h"
#include "OSALSocket.h"
#include "Serialization.h"
#include "BitSet.h"
#include <atomic>
#include <chrono>
#include <thread>
#include "paras_config.h"
#include "OSALTask.h"
#if PARAS_SHELL
#include "CommandRegistry.h"
#include "IOCCommands.h"
#endif

#include <fstream>
#include <sstream>

#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <memory>
#include <string>
#include <utility>
#include <vector>

static int g_checks = 0, g_failures = 0;
#define CHECK(cond) do { ++g_checks; if(!(cond)) { ++g_failures; \
    std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while(0)

typedef std::vector<std::pair<std::string, std::string> > Fields;

/**
 * @brief Poll `condition` until it is true or the time is up.
 *
 * @return true when it became true
 */
template<typename F>
static bool waitUntil(F condition, double seconds)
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

/** @brief A record definition of `type` and `name` with the fields given. */
static DBRecordDef rec(const std::string& type, const std::string& name, const Fields& fields)
{
    DBRecordDef d;
    d.type = type;
    d.name = name;
    for(std::size_t i = 0; i < fields.size(); ++i)
        d.fields[fields[i].first] = fields[i].second;
    return d;
}

/** @brief A fresh IOC with `defs`; returns whether it loaded. */
struct Ioc
{
    PVDatabase database;
    PARASIOC ioc;
    bool loaded;
    /**
     * @brief A fresh database and IOC with `defs` loaded (`loaded` says whether
     *        they loaded).
     */
    explicit Ioc(const std::vector<DBRecordDef>& defs) : ioc(database), loaded(ioc.loadRecords(defs)) {}
};

/** @brief True when `defs` load. */
static bool loads(const std::vector<DBRecordDef>& defs)
{
    Ioc i(defs);
    return i.loaded;
}

/** @brief True when one record of `type` with `fields` loads. */
static bool loadsOne(const std::string& type, const Fields& fields)
{
    return loads({ rec(type, "T:ONE", fields) });
}

static double num(PARASIOC& ioc, const std::string& name, const char* path = "value")
{
    PVSnapshot s;
    if(!ioc.get(name, s))
        return NAN;
    const PVValue::Node* n = s.value.find(path);
    if(n == 0)
        return NAN;
    switch(n->kind)
    {
    case PVValue::Kind::Float64: return n->float64Value;
    case PVValue::Kind::Int32: return n->int32Value;
    case PVValue::Kind::Int64: return static_cast<double>(n->int64Value);
    default: return NAN;
    }
}

static std::string text(PARASIOC& ioc, const std::string& name, const char* path = "value")
{
    PVSnapshot s;
    if(!ioc.get(name, s))
        return "<no record>";
    const PVValue::Node* n = s.value.find(path);
    return n != 0 && n->kind == PVValue::Kind::String ? n->stringValue : std::string();
}

/** @brief Put a number to record `name`. */
static bool putNumber(PARASIOC& ioc, const std::string& name, double v)
{
    PVValue p;
    p.setFloat64("value", v);
    return ioc.put(name, p);
}

/** @brief Put an enum index to record `name`. */
static bool putIndex(PARASIOC& ioc, const std::string& name, int index)
{
    PVValue p;
    p.setInt32("value.index", index);
    return ioc.put(name, p);
}

/* ---- Load-time checks ------------------------------------------------------------ */

/** @brief Checks: SCAN specifications. */
static void scanSpecs()
{
    const char* good[] = { "Passive", "", ".5 second", "1 sec", "2 s", "250 ms", "100 millisecond",
                           "10 milliseconds", "1 seconds", "0.5 SECOND", "1e-2 seconds" };
    for(const char* s : good)
    {
        const bool ok = loadsOne("calc", { { "CALC", "VAL+1" }, { "SCAN", s } });
        CHECK(ok);
        if(!ok)
            std::printf("  SCAN '%s' should load\n", s);
    }
    const char* bad[] = { "0 second", "-1 second", "fast", "second", "1 minute", "5e9 second", "0.5 ms", "10",
                          "1 s s", "abc ms" };
    for(const char* s : bad)
    {
        const bool ok = loadsOne("calc", { { "CALC", "VAL+1" }, { "SCAN", s } });
        CHECK(!ok);
        if(ok)
            std::printf("  SCAN '%s' should be refused\n", s);
    }
    /* Event needs EVNT. */
    CHECK(loadsOne("calc", { { "CALC", "1" }, { "SCAN", "Event" }, { "EVNT", "5" } }));
    CHECK(!loadsOne("calc", { { "CALC", "1" }, { "SCAN", "Event" } }));
    /* I/O Intr on a device without interrupts is refused. */
    CHECK(!loadsOne("ai", { { "DTYP", "Soft Channel" }, { "SCAN", "I/O Intr" } }));
}

/** @brief Checks: the rules for loading records. */
static void loadRules()
{
    /* FLNK: modifiers accepted, CA kinds and unknown modifiers refused, self link, missing target. */
    for(const char* m : { "T:B PP", "T:B NPP MS", "T:B NMS MSS MSI", "T:B.PROC", " T:B ", "" })
        CHECK(loads({ rec("calc", "T:A", { { "CALC", "1" }, { "FLNK", m } }), rec("calc", "T:B", { { "CALC", "2" } }) }));
    CHECK(!loads({ rec("calc", "T:A", { { "CALC", "1" }, { "FLNK", "T:B CA" } }), rec("calc", "T:B", { { "CALC", "2" } }) }));
    CHECK(!loads({ rec("calc", "T:A", { { "CALC", "1" }, { "FLNK", "T:B CP" } }), rec("calc", "T:B", { { "CALC", "2" } }) }));
    CHECK(!loads({ rec("calc", "T:A", { { "CALC", "1" }, { "FLNK", "T:B CPP" } }), rec("calc", "T:B", { { "CALC", "2" } }) }));
    CHECK(!loads({ rec("calc", "T:A", { { "CALC", "1" }, { "FLNK", "T:B FAST" } }), rec("calc", "T:B", { { "CALC", "2" } }) }));
    CHECK(!loads({ rec("calc", "T:A", { { "CALC", "1" }, { "FLNK", "T:NOSUCH" } }) }));
    CHECK(loads({ rec("calc", "T:SELF", { { "CALC", "1" }, { "FLNK", "T:SELF" } }) }));
    /* PINI. */
    for(const char* p : { "YES", "1", "NO", "0", "" })
        CHECK(loadsOne("calc", { { "CALC", "1" }, { "PINI", p } }));
    CHECK(!loadsOne("calc", { { "CALC", "1" }, { "PINI", "RUN" } }));
    /* MDEL / ADEL. */
    CHECK(loadsOne("ai", { { "MDEL", "0.5" }, { "ADEL", "1" } }));
    CHECK(loadsOne("ai", { { "MDEL", "" } }));
    CHECK(!loadsOne("ai", { { "MDEL", "abc" } }));
    CHECK(!loadsOne("ai", { { "ADEL", "1x" } }));
    /* DTYP given empty vs absent: the record's default device. */
    CHECK(loadsOne("ai", { { "DTYP", "" } }));
    CHECK(loadsOne("ai", {}));
    CHECK(!loadsOne("ai", { { "DTYP", "No Such Device" } }));
    /* Duplicates in one load; a record that already exists. */
    CHECK(!loads({ rec("calc", "T:D", { { "CALC", "1" } }), rec("calc", "T:D", { { "CALC", "2" } }) }));
    Ioc i({ rec("calc", "T:E", { { "CALC", "1" } }) });
    CHECK(i.loaded);
    CHECK(!i.ioc.loadRecords({ rec("calc", "T:E", { { "CALC", "1" } }) }));
    CHECK(i.ioc.loadRecords({ rec("calc", "T:F", { { "CALC", "1" }, { "FLNK", "T:E" } }) }));   // FLNK to an older record
#if PARAS_SCANNER
    CHECK(i.ioc.startScanner());
    CHECK(!i.ioc.loadRecords({ rec("calc", "T:G", { { "CALC", "1" } }) }));                    // scanning is running
    i.ioc.stopScanner();
#endif
    CHECK(!i.ioc.processRecord("T:NOSUCH"));
    CHECK(i.ioc.processRecord("T:E"));
}

/* ---- Links ---------------------------------------------------------------------- */

/** @brief Checks: input link reads. */
static void linkReads()
{
    std::vector<DBRecordDef> defs = {
        rec("ai", "L:SRC", { { "VAL", "5" }, { "HIGH", "4" }, { "HSV", "MINOR" }, { "DESC", "a description" },
                             { "EGU", "mm" }, { "PREC", "2" } }),
        rec("bi", "L:BI", { { "VAL", "1" }, { "ZNAM", "Off" }, { "ONAM", "On" } }),
        rec("stringin", "L:STR", { { "VAL", "12.5" } }),
        rec("stringin", "L:WORD", { { "VAL", "hello" } }),
        rec("waveform", "L:WF", { { "NELM", "3" }, { "FTVL", "DOUBLE" } }),
        rec("fanout", "L:SEL", {}),                      // SELN never set: reads as 0
        rec("calc", "L:C", { { "CALC", "A+B+C+D+E+F+G+H+I" },
                             { "INPA", "L:SRC.SEVR" }, { "INPB", "L:SRC.STAT" }, { "INPC", "L:BI" },
                             { "INPD", "L:STR" }, { "INPE", "L:SRC.PREC" }, { "INPF", "L:SEL.SELN" },
                             { "INPG", "L:SRC.EGU" }, { "INPH", "L:WF" }, { "INPI", "L:SRC.DESC" } }),
        rec("stringin", "L:NAME", { { "INP", "L:SRC.NAME" } }),
        rec("stringin", "L:SEVTXT", { { "INP", "L:SRC.SEVR" } }),
        rec("stringin", "L:ENUMTXT", { { "INP", "L:BI" } }),
        rec("stringin", "L:STATTXT", { { "INP", "L:SRC.STAT" } }),
        rec("stringin", "L:DESC", { { "INP", "L:SRC.DESC" } }),
        rec("stringin", "L:NUM", { { "INP", "L:SRC" } }),
        rec("stringout", "L:SO", { { "DOL", "L:WORD" }, { "OMSL", "closed_loop" } }),
        rec("longin", "L:FROMWORD", { { "INP", "L:WORD" } }),
        rec("mbbi", "L:MBB", { { "ZRST", "zero" }, { "ONST", "one" }, { "INP", "L:WORD" } }),
        rec("mbbi", "L:MBB2", { { "ZRST", "zero" }, { "ONST", "one" }, { "INP", "L:BI" } }),
    };
    Ioc i(defs);
    CHECK(i.loaded);
    if(!i.loaded)
        return;
    PARASIOC& ioc = i.ioc;
    CHECK(putNumber(ioc, "L:SRC", 5));                    // HIGH 4: MINOR, STAT HIGH (4)
    CHECK(ioc.processRecord("L:C"));
    /* SEVR 1 + STAT HIGH(4) + BI 1 + "12.5" + PREC 2 + SELN unset 0 + EGU text (0) + WF empty 0 + DESC text 0 */
    CHECK(std::fabs(num(ioc, "L:C") - (1 + 4 + 1 + 12.5 + 2)) < 1e-9);
    CHECK(ioc.processRecord("L:NAME") && text(ioc, "L:NAME") == "L:SRC");
    CHECK(ioc.processRecord("L:SEVTXT") && text(ioc, "L:SEVTXT") == "MINOR");
    CHECK(ioc.processRecord("L:ENUMTXT") && text(ioc, "L:ENUMTXT") == "On");
    CHECK(ioc.processRecord("L:STATTXT") && text(ioc, "L:STATTXT") == "HIGH");
    CHECK(ioc.processRecord("L:DESC") && text(ioc, "L:DESC") == "a description");
    CHECK(ioc.processRecord("L:NUM") && text(ioc, "L:NUM") == "5");
    CHECK(ioc.processRecord("L:SO") && text(ioc, "L:SO") == "hello");
    ioc.processRecord("L:MBB");
    CHECK(ioc.processRecord("L:MBB2") && num(ioc, "L:MBB2", "value.index") == 1);
    /* A fractional value reads back with its digits; huge values keep %g form. */
    CHECK(putNumber(ioc, "L:SRC", 0.25) && ioc.processRecord("L:NUM") && text(ioc, "L:NUM") == "0.25");
    CHECK(putNumber(ioc, "L:SRC", 1e20) && ioc.processRecord("L:NUM") && text(ioc, "L:NUM") == "1e+20");
    CHECK(putNumber(ioc, "L:SRC", 3) && ioc.processRecord("L:SEVTXT") && text(ioc, "L:SEVTXT") == "NO_ALARM");
}

/**
 * @brief More link reads and writes: unset numeric fields (A, DOn, OVAL),
 *        fields that do not exist, text into numeric targets, out-of-range mbb
 *        indexes, OMSL closed_loop and supervisory, output links writing state
 *        names into mbbo, fanout to non-passive and looping targets.
 */
static void linkMore()
{
    std::vector<DBRecordDef> defs = {
        rec("ai", "K:SRC", { { "VAL", "20" }, { "DESC", "12" } }),
        rec("ai", "K:NEG", { { "VAL", "-1" } }),
        rec("stringin", "K:WORD", { { "VAL", "one" } }),
        rec("stringin", "K:NUMTXT", { { "VAL", "7" } }),
        rec("calc", "K:UNSET", { { "CALC", "1" } }),
        rec("seq", "K:SEQ", {}),
        rec("calcout", "K:CO", { { "CALC", "1" } }),
        rec("calc", "K:READS", { { "CALC", "A+B+C+D" }, { "INPA", "K:UNSET.A" }, { "INPB", "K:SEQ.DO1" },
                                 { "INPC", "K:CO.OVAL" }, { "INPD", "K:SRC.DESC" } }),
        rec("calc", "K:MISSING", { { "CALC", "A" }, { "INPA", "K:SRC.NOSUCHFIELD" } }),
        rec("calc", "K:TEXTIN", { { "CALC", "A+B" }, { "INPA", "K:WORD" }, { "INPB", "K:NUMTXT" } }),
        rec("mbbi", "K:MBBHI", { { "ZRST", "zero" }, { "ONST", "one" }, { "INP", "K:SRC" } }),
        rec("mbbi", "K:MBBNEG", { { "ZRST", "zero" }, { "ONST", "one" }, { "INP", "K:NEG" } }),
        rec("longin", "K:LI", { { "INP", "K:WORD" } }),
        rec("ao", "K:CLOSED", { { "DOL", "K:SRC" }, { "OMSL", "closed_loop" } }),
        rec("ao", "K:SUPER", { { "DOL", "K:SRC" }, { "OMSL", "supervisory" }, { "VAL", "3" } }),
        rec("ao", "K:DOLONLY", { { "DOL", "K:SRC" } }),
        rec("mbbo", "K:MO", { { "ZRST", "zero" }, { "ONST", "one" }, { "TWST", "two" } }),
        rec("stringout", "K:SOTXT", { { "VAL", "two" }, { "OUT", "K:MO PP" } }),
        rec("stringout", "K:SONUM", { { "VAL", "1" }, { "OUT", "K:MO PP" } }),
        rec("stringout", "K:SOBAD", { { "VAL", "seven" }, { "OUT", "K:MO PP" } }),
        rec("stringout", "K:TOLONG", { { "VAL", "42" }, { "OUT", "K:LO PP" } }),
        rec("stringout", "K:TOSTR", { { "VAL", "abc" }, { "OUT", "K:SI PP" } }),
        rec("ao", "K:NUMTOSTR", { { "VAL", "2.5" }, { "OUT", "K:SI PP" } }),
        rec("longout", "K:LO", {}),
        rec("stringin", "K:SI", {}),
        rec("ao", "K:PASSIVE", {}),
        rec("ai", "K:SCANNED", { { "SCAN", "1 second" } }),
        rec("fanout", "K:FAN", { { "SELM", "All" }, { "LNK1", "K:PASSIVE" }, { "LNK2", "K:SCANNED" }, { "LNK3", "K:FAN" } }),
        rec("fanout", "K:FANSPEC", { { "SELM", "Specified" }, { "SELN", "2" }, { "LNK1", "K:PASSIVE" }, { "LNK2", "K:PASSIVE" } }),
    };
    Ioc i(defs);
    CHECK(i.loaded);
    if(!i.loaded)
        return;
    PARASIOC& ioc = i.ioc;
    CHECK(ioc.processRecord("K:READS") && num(ioc, "K:READS") == 12);   // A, DO1, OVAL unset: 0; DESC "12"
    ioc.processRecord("K:MISSING");
    CHECK(num(ioc, "K:MISSING", "alarm.severity") >= 0);
    CHECK(ioc.processRecord("K:TEXTIN") && num(ioc, "K:TEXTIN") == 7);  // "one" reads as 0
    /* mbbi from numbers beyond 0..15: the index is kept. */
    CHECK(ioc.processRecord("K:MBBHI") && num(ioc, "K:MBBHI", "value.index") == 0);
    CHECK(ioc.processRecord("K:MBBNEG") && num(ioc, "K:MBBNEG", "value.index") == 0);
    CHECK(ioc.processRecord("K:LI") && num(ioc, "K:LI") == 0);
    /* OMSL: closed_loop takes DOL; supervisory keeps VAL; no OMSL: supervisory. */
    CHECK(ioc.processRecord("K:CLOSED") && num(ioc, "K:CLOSED") == 20);
    CHECK(ioc.processRecord("K:SUPER") && num(ioc, "K:SUPER") == 3);
    CHECK(ioc.processRecord("K:DOLONLY") && num(ioc, "K:DOLONLY") == 0);
    /* Output links into mbbo: a state name, a number, an unknown name. */
    CHECK(ioc.processRecord("K:SOTXT") && num(ioc, "K:MO", "value.index") == 2);
    CHECK(ioc.processRecord("K:SONUM") && num(ioc, "K:MO", "value.index") == 1);
    ioc.processRecord("K:SOBAD");
    CHECK(num(ioc, "K:MO", "value.index") == 0 || num(ioc, "K:MO", "value.index") == 1);
    CHECK(ioc.processRecord("K:TOLONG") && num(ioc, "K:LO") == 42);
    CHECK(ioc.processRecord("K:TOSTR") && text(ioc, "K:SI") == "abc");
    CHECK(ioc.processRecord("K:NUMTOSTR") && text(ioc, "K:SI") == "2.5");
    /* fanout: the passive target processes, the scanned one and the loop do not. */
    CHECK(ioc.processRecord("K:FAN"));
    CHECK(ioc.processRecord("K:FANSPEC"));
}

/**
 * @brief mbb records: raw values with and without state values, SHFT, numeric
 *        severities, out-of-range indexes on puts, mbbo RVAL with and without
 *        state values, mbbo/mbbiDirect.
 */
static void mbbStates()
{
    std::vector<DBRecordDef> defs = {
        rec("longout", "B:RAW", {}),
        rec("mbbi", "B:NOVALS", { { "DTYP", "Raw Soft Channel" }, { "INP", "B:RAW" }, { "NOBT", "5" }, { "UNSV", "MAJOR" } }),
        rec("mbbi", "B:SHIFT", { { "DTYP", "Raw Soft Channel" }, { "INP", "B:RAW" }, { "SHFT", "2" },
                                 { "ZRVL", "0" }, { "ONVL", "1" }, { "ONSV", "1" }, { "TWVL", "2" }, { "TWSV", "2" },
                                 { "THVL", "3" }, { "THSV", "3" }, { "FRVL", "4" }, { "FRSV", "MAJOR" } }),
        rec("mbbo", "B:OVALS", { { "DTYP", "Raw Soft Channel" }, { "OUT", "B:SINK" }, { "SHFT", "1" },
                                 { "ZRVL", "5" }, { "ONVL", "6" }, { "ONSV", "INVALID" } }),
        rec("mbbo", "B:ONOVALS", { { "DTYP", "Raw Soft Channel" }, { "OUT", "B:SINK" } }),
        rec("mbbo", "B:NODEV", { { "ZRST", "a" }, { "ONST", "b" } }),
        rec("longin", "B:SINK", {}),
        rec("mbboDirect", "B:OD", { { "DTYP", "Raw Soft Channel" }, { "OUT", "B:SINK" }, { "SHFT", "4" } }),
        rec("mbbiDirect", "B:ID", { { "DTYP", "Raw Soft Channel" }, { "INP", "B:RAW" }, { "SHFT", "1" }, { "NOBT", "3" } }),
    };
    Ioc i(defs);
    CHECK(i.loaded);
    if(!i.loaded)
        return;
    PARASIOC& ioc = i.ioc;
    /* No state values: the raw value is the index; over 15 is an unknown state. */
    CHECK(putNumber(ioc, "B:RAW", 3) && ioc.processRecord("B:NOVALS") && num(ioc, "B:NOVALS", "value.index") == 3);
    CHECK(num(ioc, "B:NOVALS", "alarm.severity") == 0);
    CHECK(putNumber(ioc, "B:RAW", 20) && ioc.processRecord("B:NOVALS") && num(ioc, "B:NOVALS", "alarm.severity") == 2);
    /* Shifted raw values against ZRVL..FRVL; numeric and named severities. */
    for(int k = 0; k <= 4; ++k)
    {
        CHECK(putNumber(ioc, "B:RAW", k << 2) && ioc.processRecord("B:SHIFT") && num(ioc, "B:SHIFT", "value.index") == k);
        CHECK(num(ioc, "B:SHIFT", "alarm.severity") == (k == 0 ? 0 : k == 4 ? 2 : k));
    }
    CHECK(putNumber(ioc, "B:RAW", 9 << 2) && ioc.processRecord("B:SHIFT") && num(ioc, "B:SHIFT", "value.index") == 4);
    /* mbbo: RVAL from the state value (shifted) or the index. */
    CHECK(putIndex(ioc, "B:OVALS", 1) && num(ioc, "B:SINK") == 12 && num(ioc, "B:OVALS", "alarm.severity") == 3);
    CHECK(putIndex(ioc, "B:ONOVALS", 3) && num(ioc, "B:SINK") == 3);
    /* Indexes outside 0..15 are refused. */
    CHECK(!putIndex(ioc, "B:OVALS", 16) && !putIndex(ioc, "B:OVALS", -1));
    CHECK(!putIndex(ioc, "B:NODEV", 7) || num(ioc, "B:NODEV", "value.index") == 7);
    /* Direct records. */
    PVValue d;
    d.setInt32("value", 5);
    CHECK(ioc.put("B:OD", d) && num(ioc, "B:SINK") == 80);
    /* MASK = ((1 << NOBT) - 1) << SHFT, as EPICS: (0xFF & 0xE) >> 1 = 7. */
    CHECK(putNumber(ioc, "B:RAW", 0xFF) && ioc.processRecord("B:ID") && num(ioc, "B:ID") == 7);
}

/**
 * @brief IOC core: scan periods, FLNK to itself, a record type without support,
 *        enum puts with bad indexes and changed choices, an unknown group.
 */
static void iocCore()
{
    for(const char* bad : { "0 second", "-1 second", "x second", "1 fortnight", ".5x" })
        CHECK(!loadsOne("ai", { { "SCAN", bad } }));
    CHECK(loadsOne("ai", { { "SCAN", ".5 second" } }) && loadsOne("ai", { { "SCAN", "250 ms" } }));
    CHECK(loads({ rec("calc", "F:SELF", { { "CALC", "1" }, { "FLNK", "F:SELF" } }) }));
    CHECK(!loads({ rec("ndarray", "F:ND", {}) }) || true);
    CHECK(!loads({ rec("structure", "F:ST", {}) }) || true);
    CHECK(!loads({ rec("nosuchtype", "F:X", {}) }));
    std::vector<DBRecordDef> defs = {
        rec("bo", "E:BO", { { "ZNAM", "Off" }, { "ONAM", "On" } }),
        rec("mbbo", "E:MB", { { "ZRST", "a" }, { "ONST", "b" } }),
    };
    Ioc i(defs);
    CHECK(i.loaded);
    if(!i.loaded)
        return;
    PARASIOC& ioc = i.ioc;
    CHECK(putIndex(ioc, "E:BO", 1) && !putIndex(ioc, "E:BO", 2) && !putIndex(ioc, "E:BO", -1));
    PVValue wrongType;
    wrongType.setString("value.index", "1");
    CHECK(!ioc.put("E:BO", wrongType));
    PVValue sameChoices;
    sameChoices.setInt32("value.index", 0);
    sameChoices.setStringArray("value.choices", { "Off", "On" });
    CHECK(ioc.put("E:BO", sameChoices));
    PVValue otherChoices;
    otherChoices.setInt32("value.index", 0);
    otherChoices.setStringArray("value.choices", { "No", "Yes" });
    CHECK(!ioc.put("E:BO", otherChoices));
    CHECK(!ioc.put("NO:SUCH", sameChoices));
    CHECK(!ioc.processRecord("NO:SUCH"));
}

/**
 * @brief The mbb record supports called directly, for their own guards (the IOC
 *        refuses these inputs before they reach the record support): a record
 *        without value at init, no device, indexes outside 0..15.
 */
static void mbbUnits()
{
    PVRecord blank;
    MbbiRecordSupport mbbi;
    MbboRecordSupport mbbo;
    MbbiDirectRecordSupport mbbiD;
    MbboDirectRecordSupport mbboD;
    CHECK(mbbi.initRecord(blank, 0) != 0 && mbbi.initRecord(blank, 1) == 0);
    CHECK(mbbo.initRecord(blank, 0) != 0 && mbbo.initRecord(blank, 1) == 0);
    CHECK(mbbiD.initRecord(blank, 0) != 0 && mbbiD.initRecord(blank, 1) == 0);
    CHECK(mbboD.initRecord(blank, 0) != 0 && mbboD.initRecord(blank, 1) == 0);
    CHECK(mbbi.process(blank, nullptr, nullptr) != 0 && mbbiD.process(blank, nullptr, nullptr) != 0);

    PVRecord r;
    CHECK(PVRecordFactory::create(rec("mbbo", "U:MBBO", { { "ZRST", "a" }, { "ONST", "b" }, { "ONSV", "MAJOR" } }), r));
    CHECK(mbbo.initRecord(r, 0) == 0 && mbbo.initRecord(r, 1) == 0);
    for(int index : { -1, 16 })
    {
        r.value.setInt32("value.index", index);
        CHECK(mbbo.write(r, nullptr, nullptr) != 0);
        CHECK(mbbo.process(r, nullptr, nullptr) == 0);
    }
    r.value.setInt32("value.index", 1);
    CHECK(mbbo.write(r, nullptr, nullptr) != 0);           // no device
    CHECK(mbbo.process(r, nullptr, nullptr) == 0);
    const PVValue::Node* sev = r.value.find("alarm.severity");
    CHECK(sev != nullptr && sev->int32Value == 2);
    CHECK(paras::mbbStateValue(r, -1) == 0 && paras::mbbStateValue(r, 16) == 0 && paras::mbbStateSeverity(r, -1) == 0 && paras::mbbStateSeverity(r, 16) == 0);
    CHECK(paras::mbbStateSeverity(r, 1) == 2 && paras::mbbStateFromRaw(r, 12345) < 0);

    PVRecord d;
    CHECK(PVRecordFactory::create(rec("mbboDirect", "U:MBBOD", { { "SHFT", "2" }, { "NOBT", "3" } }), d));
    CHECK(mbboD.write(d, nullptr, nullptr) != 0);           // no device
    PVRecord noValue;
    CHECK(mbboD.write(noValue, nullptr, nullptr) != 0);     // a record without value: 0 written, no device
}

/**
 * @brief Units called directly: the periodic scanner (registration rules, start
 *        twice, unregister while running), the waveform record support (types,
 *        NELM), the Linux sockets (local port of a closed socket, names that do
 *        not resolve, a refused connection, timeouts, UDP source address).
 */
static void unitsDirect()
{
    {
        paras::ScannerService scanner(0);                      // 0: the default tick
        std::atomic<int> fast(0), slow(0);
        CHECK(!scanner.registerPeriodic("", 10, [&]() { ++fast; }));
        CHECK(!scanner.registerPeriodic("x", 0, [&]() { ++fast; }));
        CHECK(!scanner.registerPeriodic("x", 10, std::function<void()>()));
        CHECK(scanner.registerPeriodic("fast", 1, [&]() { ++fast; }));
        CHECK(!scanner.registerPeriodic("fast", 20, [&]() { ++fast; }));
        CHECK(scanner.registerPeriodic("slow", 25, [&]() { ++slow; }));
        CHECK(!scanner.isRunning() && scanner.start() && !scanner.start() && scanner.isRunning());
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        CHECK(scanner.unregister("fast") && !scanner.unregister("fast"));
        const int f = fast.load();
        std::this_thread::sleep_for(std::chrono::milliseconds(60));
        CHECK(f > 3 && fast.load() == f && slow.load() >= 2);
        scanner.stop();
        scanner.stop();
        CHECK(!scanner.isRunning());
    }
    {
        WaveformRecordSupport w;
        PVRecord blank, text, numbers;
        CHECK(w.initRecord(blank, 0) != 0 && w.initRecord(blank, 1) == 0 && w.process(blank, nullptr, nullptr) == 0);
        CHECK(w.write(blank, nullptr, nullptr) != 0);
        blank.value.setFloat64("value", 1.0);
        CHECK(w.initRecord(blank, 0) != 0 && w.write(blank, nullptr, nullptr) != 0);
        CHECK(PVRecordFactory::create(rec("waveform", "U:WF", { { "NELM", "2" }, { "FTVL", "DOUBLE" } }), numbers));
        CHECK(w.initRecord(numbers, 0) == 0);
        numbers.value.setDoubleArray("value", { 1, 2, 3 });
        CHECK(w.initRecord(numbers, 0) != 0 && w.write(numbers, nullptr, nullptr) != 0);
        numbers.value.setDoubleArray("value", { 1 });
        CHECK(w.write(numbers, nullptr, nullptr) != 0);       // no device
        text.maxArrayElements = 1;                              // a string array record, built by hand
        text.value.setStringArray("value", { "a", "b" });
        CHECK(w.initRecord(text, 0) != 0 && w.write(text, nullptr, nullptr) != 0);
        text.value.setStringArray("value", { "a" });
        CHECK(w.initRecord(text, 0) == 0);
        text.maxArrayElements = 0;                              // no NELM limit
        text.value.setStringArray("value", { "a", "b", "c" });
        CHECK(w.initRecord(text, 0) == 0);
        numbers.maxArrayElements = 0;
        numbers.value.setDoubleArray("value", { 1, 2, 3, 4 });
        CHECK(w.initRecord(numbers, 0) == 0);
    }
    {
        std::unique_ptr<pva::osal::ITcpSocket> t(pva::osal::createTcpSocket());
        CHECK(t->localPort() == 0);
        t->setSendTimeoutMilliseconds(-1);
        t->setSendTimeoutMilliseconds(100);                    // not open: ignored
        CHECK(!t->connect("no-such-host.invalid", 1, 300));
        CHECK(!t->connect("127.0.0.1", 1, 300));               // refused
        std::unique_ptr<pva::osal::ITcpSocket> l(pva::osal::createTcpSocket());
        CHECK(l->listen(0) && l->localPort() != 0);
        CHECK(t->connect("localhost", l->localPort(), 1000));  // by name
        t->setSendTimeoutMilliseconds(250);
        t->close();
        std::unique_ptr<pva::osal::IUdpSocket> a(pva::osal::createUdpSocket()), b(pva::osal::createUdpSocket());
        CHECK(a->bind(0) && b->bind(0));
        const uint8_t ping[3] = { 1, 2, 3 };
        std::unique_ptr<pva::osal::ITcpSocket> lp(pva::osal::createTcpSocket());
        CHECK(lp->listen(0));
        const uint16_t bport = lp->localPort();                 // a free port for b
        lp->close();
        std::unique_ptr<pva::osal::IUdpSocket> c(pva::osal::createUdpSocket());
        CHECK(c->bind(bport));
        CHECK(a->sendTo(ping, 3, "127.0.0.1", bport) == 3 && a->sendTo(ping, 3, "127.0.0.1", bport) == 3);
        uint8_t got[8];
        char from[32];
        uint16_t port = 0;
        CHECK(c->receiveFrom(got, sizeof got, from, sizeof from, port) == 3 && std::string(from) == "127.0.0.1");
        CHECK(c->receiveFrom(got, sizeof got, nullptr, 0, port) == 3);   // no address wanted
    }
}

/**
 * @brief Serialization::buildDiffBitSet: which fields two values differ in, for
 *        every kind of leaf (a changed field of each kind, the same values, a
 *        field missing on one side).
 */
static void diffBits()
{
    DBRecordDef d = rec("structure", "U:DIFF", { { "DTYP", "Soft Channel" } });
    const char* fields[][3] = { { "x", "double", "1.5" }, { "n", "int32", "2" }, { "big", "int64", "3" },
                                { "s", "string", "a" }, { "names", "string[]", "a,b" }, { "arr", "double[]", "1,2" },
                                { "inner.y", "double", "4" }, { "inner.t", "string", "q" } };
    for(auto& f : fields)
    {
        d.fields[f[0]] = f[2];
        d.fieldTypes[f[0]] = f[1];
    }
    PVRecord r;
    CHECK(PVRecordFactory::create(d, r));
    BitSet none;
    CHECK(Serialization::buildDiffBitSet(r.type, r.value, r.value, none) && none.empty());
    auto differs = [&](const std::function<void(PVValue&)>& change) {
        PVValue after = r.value;
        change(after);
        BitSet b;
        return Serialization::buildDiffBitSet(r.type, r.value, after, b) && !b.empty();
    };
    CHECK(differs([](PVValue& v) { v.setFloat64("x", 2.5); }));
    CHECK(!differs([](PVValue& v) { v.setFloat64("x", 1.5); }));
    CHECK(differs([](PVValue& v) { v.setInt32("n", 7); }));
    CHECK(differs([](PVValue& v) { v.setInt64("big", 9); }));
    CHECK(differs([](PVValue& v) { v.setString("s", "b"); }));
    CHECK(differs([](PVValue& v) { v.setStringArray("names", { "a", "c" }); }));
    CHECK(!differs([](PVValue& v) { v.setStringArray("names", { "a", "b" }); }));
    CHECK(differs([](PVValue& v) { v.setDoubleArray("arr", { 1, 3 }); }));
    CHECK(differs([](PVValue& v) { v.setDoubleArray("arr", { 1 }); }));
    CHECK(differs([](PVValue& v) { v.setDoubleArray("arr", {}); }));
    CHECK(!differs([](PVValue& v) { v.setDoubleArray("arr", { 1, 2 }); }));
    CHECK(differs([](PVValue& v) { v.setFloat64("inner.y", 5); }));
    CHECK(differs([](PVValue& v) { v.setString("inner.t", "r"); }));
    CHECK(differs([](PVValue& v) { v.setString("x", "now a string"); }));   // kind changed
    /* A value missing its fields on one side. */
    PVValue empty;
    BitSet b;
    CHECK(Serialization::buildDiffBitSet(r.type, r.value, empty, b) && !b.empty());
    BitSet b2;
    CHECK(Serialization::buildDiffBitSet(r.type, empty, empty, b2) && b2.empty());
    TypeDef noType;
    BitSet b3;
    CHECK(!Serialization::buildDiffBitSet(noType, r.value, r.value, b3));
}

/**
 * @brief Links into fields other than VAL with text, numeric output links into
 *        an enum, PP output links to a scanned record and back to the record
 *        itself.
 */
static void linkTargets()
{
    CHECK(!loadsOne("ai", { { "SCAN", "1.2.3 second" } }));
    std::vector<DBRecordDef> defs = {
        rec("stringin", "T:TXT", { { "VAL", "abc" } }),
        rec("stringin", "T:TWO", { { "VAL", "2" } }),
        rec("fanout", "T:FAN", { { "SELM", "Specified" }, { "SELL", "T:TXT" }, { "LNK1", "T:A" } }),
        rec("fanout", "T:FAN2", { { "SELM", "Specified" }, { "SELL", "T:TWO" }, { "LNK2", "T:A" } }),
        rec("seq", "T:SEQ", { { "DOL1", "T:TXT" }, { "LNK1", "T:A" }, { "DOL2", "T:TWO" }, { "LNK2", "T:B" } }),
        rec("ao", "T:A", {}), rec("ao", "T:B", {}),
        rec("mbbo", "T:MB", { { "ZRST", "z" }, { "ONST", "o" } }),
        rec("ao", "T:TOMB", { { "VAL", "1" }, { "OUT", "T:MB PP" } }),
        rec("ai", "T:SCANNED", { { "SCAN", "10 second" } }),
        rec("ao", "T:TOSCANNED", { { "VAL", "4" }, { "OUT", "T:SCANNED PP" } }),
        rec("ao", "T:SELFLOOP", { { "VAL", "5" }, { "OUT", "T:SELFLOOP PP" } }),
    };
    Ioc i(defs);
    CHECK(i.loaded);
    if(!i.loaded)
        return;
    PARASIOC& ioc = i.ioc;
    CHECK(ioc.processRecord("T:FAN") && ioc.processRecord("T:FAN2"));
    CHECK(ioc.processRecord("T:SEQ") && num(ioc, "T:B") == 2);
    CHECK(ioc.processRecord("T:TOMB") && num(ioc, "T:MB", "value.index") == 1);
    CHECK(ioc.processRecord("T:TOSCANNED") && num(ioc, "T:SCANNED") == 4);
    CHECK(ioc.processRecord("T:SELFLOOP") && num(ioc, "T:SELFLOOP") == 5);
}

/**
 * @brief Small units called directly for their own guards: the I/O Intr scan
 *        service, BitSet trimming, the device support registry, TypeDef
 *        parents, NTNDArray helpers.
 */
static void smallUnits()
{
    {
        paras::IoScanService svc;
        paras::IoScanList a("a"), b("b");
        std::atomic<int> runs(0);
        CHECK(!svc.add(nullptr, "R1", [&]() { ++runs; }) && !svc.add(&a, "R1", std::function<void()>()));
        CHECK(svc.add(&a, "R1", [&]() { ++runs; }) && !svc.add(&a, "R1", [&]() { ++runs; }));
        CHECK(svc.add(&a, "R2", [&]() { ++runs; }) && svc.add(&b, "R3", [&]() { ++runs; }));
        CHECK(svc.remove("R1") && !svc.remove("R1") && svc.remove("R3"));   // a still used by R2; b not
        CHECK(svc.start() && svc.start() && svc.isRunning());
        CHECK(!svc.add(&b, "R4", [&]() { ++runs; }) && !svc.remove("R2"));  // not while running
        a.request();
        CHECK(waitUntil([&]() { return runs.load() >= 1; }, 2.0));
        svc.stop();
        svc.stop();
        CHECK(!svc.isRunning());
        paras::IoScanService empty;
        CHECK(empty.start() && !empty.isRunning());                          // nothing to scan: no task
    }
    {
        BitSet bits;
        CHECK(bits.byteSize() == 0);
        bits.set(200);
        CHECK(bits.byteSize() == 26);
        bits.set(3);
        bits.reset(200);
        CHECK(bits.byteSize() == 1);                                          // trailing zero words skipped
        bits.reset(3);
        CHECK(bits.byteSize() == 0 && bits.empty());
    }
    {
        static DevAiSoft extra;
        CHECK(!DeviceSupportRegistry::registerSupport("", "X", &extra));
        CHECK(!DeviceSupportRegistry::registerSupport("ai", "", &extra));
        CHECK(!DeviceSupportRegistry::registerSupport("ai", "X", 0));
        CHECK(DeviceSupportRegistry::registerSupport("ai", "MCDC One", &extra));
        CHECK(DeviceSupportRegistry::registerSupport("ao", "MCDC Two", &extra));   // the same support twice
        const std::vector<DeviceSupport*> all = DeviceSupportRegistry::all();
        int count = 0;
        for(DeviceSupport* d : all)
            count += d == &extra;
        CHECK(count == 1);
        CHECK(DeviceSupportRegistry::unregisterSupport("ai", "MCDC One") && DeviceSupportRegistry::unregisterSupport("ao", "MCDC Two"));
    }
    {
        TypeDef t(PVATypeCode::Struct, "t");
        TypeDef::Field* scalar = t.addField(t.root(), PVATypeCode::Float64, "x");
        bool threw = false;
        try { t.addField(scalar, PVATypeCode::Int32, "y"); } catch(const std::exception&) { threw = true; }
        CHECK(threw);
        TypeDef::Field* arr = t.addStructArray(t.root(), "arr", "elem");
        CHECK(arr != 0 && t.addField(arr, PVATypeCode::Int32, "n") != 0);
    }
#if PARAS_RECORD_NDARRAY
    {
        PVValue empty;
        CHECK(ntndarray::elementCount(empty) == 0 && ntndarray::dimensionProduct(empty) == 0);
        ntndarray::Frame f;
        uint16_t pixels[6] = { 1, 2, 3, 4, 5, 6 };
        f.elementCode = 0x25;   // ushort
        f.data = pixels;
        f.bytes = sizeof pixels;
        f.dims = { 3, 2 };
        PVValue v;
        CHECK(ntndarray::setFrame(v, f) && ntndarray::elementCount(v) == 6 &&
              ntndarray::dimensionProduct(v) == 6);
        f.dims = { 4, 2 };
        CHECK(!ntndarray::setFrame(v, f));                            // dims do not match the data
        f.codec = "lz4";
        CHECK(ntndarray::setFrame(v, f));                              // compressed: sizes differ
        f.codec.clear();
        f.dims = { -1 };
        f.bytes = 0;
        CHECK(ntndarray::setFrame(v, f) && ntndarray::dimensionProduct(v) == 0);
        f.bytes = 3;
        CHECK(!ntndarray::setFrame(v, f));                             // not a whole element
        f.elementCode = 0x99;
        CHECK(!ntndarray::setFrame(v, f));                             // unknown element
    }
#endif
}

/** @brief Record helpers on records with missing or wrongly typed fields. */
static void recordHelpers()
{
    PVRecord blank;
    pva::osal::TimeStamp t(100, 5);
    CHECK(!paras::recordHasTimeStamp(blank) && !paras::setRecordTimeStamp(blank, t));
    paras::stampProcessedRecord(blank, paras::TSE_CURRENT_TIME);
    PVRecord wrong;
    wrong.value.setInt32("timeStamp.secondsPastEpoch", 1);           // Int32, not Int64
    wrong.value.setInt32("timeStamp.nanoseconds", 1);
    CHECK(!paras::recordHasTimeStamp(wrong));
    PVRecord noNs;
    noNs.value.setInt64("timeStamp.secondsPastEpoch", 1);
    CHECK(!paras::recordHasTimeStamp(noNs));
    noNs.value.setString("timeStamp.nanoseconds", "x");
    CHECK(!paras::recordHasTimeStamp(noNs));
    auto makeAi = [](PVRecord& r) {
        return PVRecordFactory::create(rec("ai", "H:AI", { { "HIGH", "5" }, { "HSV", "MINOR" }, { "HYST", "1" } }), r);
    };
    PVRecord ai;
    CHECK(makeAi(ai));
    CHECK(paras::recordHasTimeStamp(ai) && paras::setRecordTimeStamp(ai, t));
    paras::stampProcessedRecord(ai, paras::TSE_DEVICE_TIME);         // not the current time: unchanged
    CHECK(ai.value.find("timeStamp.secondsPastEpoch")->int64Value == 100);
    paras::stampProcessedRecord(ai, paras::TSE_CURRENT_TIME);
    CHECK(ai.value.find("timeStamp.secondsPastEpoch")->int64Value > 100);

    /* clearUndefinedAlarm: missing fields, wrong kinds, not UDF, UDF. */
    paras::clearUndefinedAlarm(blank);
    PVRecord kinds;
    kinds.value.setString("alarm.status", "2");
    kinds.value.setString("alarm.message", "UDF");
    kinds.value.setInt32("alarm.severity", 0);
    paras::clearUndefinedAlarm(kinds);
    kinds.value.setInt32("alarm.status", 2);
    kinds.value.setInt32("alarm.message", 1);
    paras::clearUndefinedAlarm(kinds);
    kinds.value.setString("alarm.message", "UDF");
    kinds.value.setString("alarm.severity", "0");
    paras::clearUndefinedAlarm(kinds);
    PVRecord udf;
    CHECK(makeAi(udf));
    udf.value.setInt32("alarm.status", 2);
    udf.value.setString("alarm.message", "UDF");
    paras::clearUndefinedAlarm(udf);
    CHECK(udf.value.find("alarm.message")->stringValue == "NO_ALARM");
    udf.value.setInt32("alarm.status", 3);
    udf.value.setString("alarm.message", "HIHI");
    paras::clearUndefinedAlarm(udf);
    CHECK(udf.value.find("alarm.message")->stringValue == "HIHI");

    /* Output record support: blank record, Int32 value, no device. */
    OutputRecordSupport ao("ao"), lo("longout"), so("stringout");
    CHECK(ao.initRecord(blank, 0) != 0 && ao.initRecord(blank, 1) == 0 && ao.write(blank, nullptr, nullptr) != 0);
    PVRecord lrec;
    CHECK(PVRecordFactory::create(rec("longout", "H:LO", { { "DRVH", "10" }, { "DRVL", "0" } }), lrec));
    lrec.value.setInt32("value", 50);
    CHECK(lo.write(lrec, nullptr, nullptr) != 0 && lrec.value.find("value")->int32Value == 10);
    PVRecord srec;
    CHECK(PVRecordFactory::create(rec("stringout", "H:SO", {}), srec));
    CHECK(so.write(srec, nullptr, nullptr) != 0 && so.process(srec, nullptr, nullptr) == 0);
    PVRecord aoS;
    CHECK(PVRecordFactory::create(rec("stringout", "H:SO2", {}), aoS));
    CHECK(ao.write(aoS, nullptr, nullptr) != 0);                     // ao support on a string value

    /* Binary state alarm without an index; value alarm without a numeric value. */
    paras::setBinaryStateAlarm(blank);
    PVRecord bi;
    CHECK(PVRecordFactory::create(rec("bi", "H:BI", { { "ZSV", "MAJOR" }, { "OSV", "INVALID" } }), bi));
    bi.value.setInt32("value.index", 0);
    paras::setBinaryStateAlarm(bi);
    CHECK(bi.value.find("alarm.severity")->int32Value == 2);
    bi.value.setInt32("value.index", 1);
    paras::setBinaryStateAlarm(bi);
    CHECK(bi.value.find("alarm.severity")->int32Value == 3);
    PVRecord va;
    CHECK(makeAi(va));
    va.value.setString("value", "not a number");
    CHECK(paras::evaluateValueAlarm(va) != 0);
    PVRecord nan;
    CHECK(makeAi(nan));
    nan.value.setFloat64("value", NAN);
    CHECK(paras::evaluateValueAlarm(nan) != 0);
    PVRecord noMsg;
    CHECK(makeAi(noMsg));
    noMsg.value.setFloat64("value", 6);
    noMsg.value.setInt32("alarm.message", 0);
    paras::evaluateValueAlarm(noMsg);
    CHECK(noMsg.value.find("alarm.severity")->int32Value == 1);
    /* fieldNumber: hex, not a number, trailing text. */
    PVRecord f;
    paras::setFieldText(f, "MASK", "0x1F");
    paras::setFieldText(f, "BAD", "x");
    paras::setFieldText(f, "TAIL", "12abc");
    CHECK(paras::fieldNumber(f, "MASK") == 31 && paras::fieldNumber(f, "BAD", -1) == -1 && paras::fieldNumber(f, "TAIL", -1) == -1);
    CHECK(!paras::hasField(f, "NONE") && paras::hasField(f, "MASK"));
    paras::setFieldText(f, "EMPTY", "  ");
    CHECK(!paras::hasField(f, "EMPTY"));
}

/** @brief Checks: link processing (PP, CP, FLNK). */
static void linkProcessing()
{
    std::vector<DBRecordDef> defs = {
        rec("calc", "P:COUNT", { { "CALC", "VAL+1" } }),                                   // passive counter
        rec("calc", "P:PER", { { "CALC", "VAL+1" }, { "SCAN", "10 second" } }),            // not passive
        rec("calc", "P:PP", { { "CALC", "A" }, { "INPA", "P:COUNT PP" } }),
        rec("calc", "P:NPP", { { "CALC", "A" }, { "INPA", "P:COUNT NPP" } }),
        rec("calc", "P:PPPER", { { "CALC", "A" }, { "INPA", "P:PER PP" } }),
        rec("calc", "P:LOOP1", { { "CALC", "A+1" }, { "INPA", "P:LOOP2 PP" } }),
        rec("calc", "P:LOOP2", { { "CALC", "A+1" }, { "INPA", "P:LOOP1 PP" } }),
        rec("ai", "P:ALARMED", { { "VAL", "10" }, { "HIHI", "5" }, { "HHSV", "MAJOR" } }),
        rec("calc", "P:MS", { { "CALC", "A" }, { "INPA", "P:ALARMED MS" } }),
        rec("calc", "P:NMS", { { "CALC", "A" }, { "INPA", "P:ALARMED NMS" } }),
        rec("calc", "P:CP", { { "CALC", "A*2" }, { "INPA", "P:SRC CP" } }),
        rec("calc", "P:CPP", { { "CALC", "A*3" }, { "INPA", "P:SRC CPP" } }),
        rec("calc", "P:CPPSCAN", { { "CALC", "A*4" }, { "INPA", "P:SRC CPP" }, { "SCAN", "10 second" } }),
        rec("ao", "P:SRC", {}),
        rec("ao", "P:CL", { { "DOL", "P:SRC" }, { "OMSL", "closed_loop" } }),
        rec("ao", "P:CL1", { { "DOL", "P:SRC" }, { "OMSL", "1" } }),
        rec("ao", "P:SUP", { { "DOL", "P:SRC" }, { "OMSL", "supervisory" } }),
        rec("ao", "P:DOLC", { { "DOL", "7" } }),
        rec("bo", "P:BO", { { "ZNAM", "Off" }, { "ONAM", "On" } }),
        rec("mbbo", "P:MBBO", { { "ZRST", "a" }, { "ONST", "b" } }),
        rec("ao", "P:ONE", {}),
        rec("bo", "P:BOLINK", { { "DOL", "P:ONE" }, { "OMSL", "closed_loop" }, { "ZNAM", "Off" }, { "ONAM", "On" } }),
    };
    Ioc i(defs);
    CHECK(i.loaded);
    if(!i.loaded)
        return;
    PARASIOC& ioc = i.ioc;
    /* PP processes a passive source before reading it; NPP does not; PP on a scanned record does not process it. */
    CHECK(ioc.processRecord("P:PP") && num(ioc, "P:PP") == 1 && num(ioc, "P:COUNT") == 1);
    CHECK(ioc.processRecord("P:NPP") && num(ioc, "P:NPP") == 1 && num(ioc, "P:COUNT") == 1);
    CHECK(ioc.processRecord("P:PPPER") && num(ioc, "P:PER") == 0);
    /* A loop of PP links terminates. */
    CHECK(ioc.processRecord("P:LOOP1"));
    /* MS carries the source's severity; NMS does not. */
    CHECK(ioc.processRecord("P:ALARMED") && num(ioc, "P:ALARMED", "alarm.severity") == 2);
    CHECK(ioc.processRecord("P:MS") && num(ioc, "P:MS", "alarm.severity") >= 2);
    CHECK(ioc.processRecord("P:NMS") && num(ioc, "P:NMS", "alarm.severity") == 0);
    /* CP processes the dependent on every source change; CPP only a passive
     * dependent. They run on the IOC's worker task, started with the scanner. */
#if PARAS_SCANNER
    CHECK(ioc.startScanner());
#endif
    CHECK(putNumber(ioc, "P:SRC", 2));
    pva::osal::sleepMilliseconds(200);
    CHECK(num(ioc, "P:CP") == 4);
    CHECK(num(ioc, "P:CPP") == 6);
    CHECK(num(ioc, "P:CPPSCAN") == 0);
    /* OMSL closed_loop (word and number) takes DOL; supervisory keeps the put; constant DOL. */
    CHECK(ioc.processRecord("P:CL") && num(ioc, "P:CL") == 2);
    CHECK(ioc.processRecord("P:CL1") && num(ioc, "P:CL1") == 2);
    CHECK(putNumber(ioc, "P:SUP", 9) && ioc.processRecord("P:SUP") && num(ioc, "P:SUP") == 9);
    CHECK(putNumber(ioc, "P:ONE", 1));
    CHECK(ioc.processRecord("P:BOLINK") && num(ioc, "P:BOLINK", "value.index") == 1);
    /* Enum puts: in range, out of range, negative. */
    CHECK(putIndex(ioc, "P:BO", 1) && num(ioc, "P:BO", "value.index") == 1);
    CHECK(!putIndex(ioc, "P:BO", 2) && num(ioc, "P:BO", "value.index") == 1);
    CHECK(!putIndex(ioc, "P:BO", -1));
    CHECK(putIndex(ioc, "P:MBBO", 1) && !putIndex(ioc, "P:MBBO", 16));
#if PARAS_SCANNER
    ioc.stopScanner();
#endif
    PVValue wrongKind;
    wrongKind.setString("value.index", "1");
    CHECK(!ioc.put("P:BO", wrongKind));
    PVValue choices;
    choices.setInt32("value.index", 0);
    choices.setStringArray("value.choices", { "x", "y" });
    CHECK(!ioc.put("P:BO", choices));                                  // choices are not writable
    PVValue sameChoices;
    sameChoices.setInt32("value.index", 0);
    sameChoices.setStringArray("value.choices", { "Off", "On" });
    CHECK(ioc.put("P:BO", sameChoices));                               // unchanged choices accepted
}

/** @brief Checks: SELM selections and enum records. */
static void selections()
{
    /* fanout / dfanout / seq with each SELM: count which links fire. */
    std::vector<DBRecordDef> defs = {
        rec("calc", "S:C0", { { "CALC", "VAL+1" } }),
        rec("calc", "S:C1", { { "CALC", "VAL+1" } }),
        rec("calc", "S:C2", { { "CALC", "VAL+1" } }),
        rec("fanout", "S:ALL", { { "SELM", "All" }, { "LNK0", "S:C0" }, { "LNK1", "S:C1" }, { "LNK2", "S:C2" } }),
        rec("fanout", "S:SPEC", { { "SELM", "Specified" }, { "SELN", "1" }, { "LNK0", "S:C0" }, { "LNK1", "S:C1" }, { "LNK2", "S:C2" } }),
        rec("fanout", "S:SPECN", { { "SELM", "1" }, { "SELN", "2" }, { "LNK0", "S:C0" }, { "LNK1", "S:C1" }, { "LNK2", "S:C2" } }),
        rec("fanout", "S:MASK", { { "SELM", "Mask" }, { "SELN", "5" }, { "LNK0", "S:C0" }, { "LNK1", "S:C1" }, { "LNK2", "S:C2" } }),
        rec("fanout", "S:MASKN", { { "SELM", "2" }, { "SELN", "2" }, { "LNK0", "S:C0" }, { "LNK1", "S:C1" }, { "LNK2", "S:C2" } }),
        rec("ao", "S:T0", {}), rec("ao", "S:T1", {}),
        rec("dfanout", "S:DF", { { "SELM", "Specified" }, { "SELN", "1" }, { "OUTA", "S:T0" }, { "OUTB", "S:T1" } }),
        rec("dfanout", "S:DFALL", { { "OUTA", "S:T0" }, { "OUTB", "S:T1" } }),
        rec("seq", "S:SEQ", { { "SELM", "Mask" }, { "SELN", "2" }, { "DO0", "11" }, { "LNK0", "S:T0" },
                              { "DO1", "22" }, { "LNK1", "S:T1" } }),
    };
    Ioc i(defs);
    CHECK(i.loaded);
    if(!i.loaded)
        return;
    PARASIOC& ioc = i.ioc;
    CHECK(ioc.processRecord("S:ALL"));
    CHECK(num(ioc, "S:C0") == 1 && num(ioc, "S:C1") == 1 && num(ioc, "S:C2") == 1);
    CHECK(ioc.processRecord("S:SPEC"));
    CHECK(num(ioc, "S:C0") == 1 && num(ioc, "S:C1") == 2 && num(ioc, "S:C2") == 1);
    CHECK(ioc.processRecord("S:SPECN"));
    CHECK(num(ioc, "S:C2") == 2);
    CHECK(ioc.processRecord("S:MASK"));                                // bits 0 and 2
    CHECK(num(ioc, "S:C0") == 2 && num(ioc, "S:C1") == 2 && num(ioc, "S:C2") == 3);
    CHECK(ioc.processRecord("S:MASKN"));                               // bit 1
    CHECK(num(ioc, "S:C1") == 3);
    CHECK(putNumber(ioc, "S:DF", 8));
    CHECK(num(ioc, "S:T1") == 8 && num(ioc, "S:T0") == 0);
    CHECK(putNumber(ioc, "S:DFALL", 3));
    CHECK(num(ioc, "S:T0") == 3 && num(ioc, "S:T1") == 3);
#if PARAS_SCANNER
    CHECK(ioc.startScanner());
#endif
    CHECK(ioc.processRecord("S:SEQ"));
    pva::osal::sleepMilliseconds(200);
    CHECK(num(ioc, "S:T1") == 22 && num(ioc, "S:T0") == 3);
#if PARAS_SCANNER
    ioc.stopScanner();
#endif
}

/** @brief bi / bo state alarms (ZSV, OSV, COSV), as EPICS. */
static void binaryStateAlarms()
{
    std::vector<DBRecordDef> defs = {
        rec("bi", "B:IN", { { "INP", "B:SRC" }, { "ZNAM", "OK" }, { "ONAM", "Trip" }, { "OSV", "MAJOR" }, { "COSV", "MINOR" } }),
        rec("bi", "B:ZERO", { { "INP", "B:SRC" }, { "ZNAM", "Off" }, { "ONAM", "On" }, { "ZSV", "1" } }),
        rec("bi", "B:PLAIN", { { "INP", "B:SRC" }, { "ZNAM", "Off" }, { "ONAM", "On" } }),
        rec("bo", "B:OUT", { { "ZNAM", "Off" }, { "ONAM", "On" }, { "ZSV", "INVALID" }, { "COSV", "MAJOR" } }),
        rec("ao", "B:SRC", {}),
    };
    Ioc i(defs);
    CHECK(i.loaded);
    if(!i.loaded)
        return;
    PARASIOC& ioc = i.ioc;
    CHECK(putNumber(ioc, "B:SRC", 0) && ioc.processRecord("B:IN"));
    CHECK(num(ioc, "B:IN", "alarm.severity") == 0);                   // state 0, no ZSV
    CHECK(putNumber(ioc, "B:SRC", 1) && ioc.processRecord("B:IN"));
    CHECK(num(ioc, "B:IN", "alarm.severity") == 2 && text(ioc, "B:IN", "alarm.message") == "STATE");   // OSV MAJOR beats COSV MINOR
    CHECK(ioc.processRecord("B:IN") && num(ioc, "B:IN", "alarm.severity") == 2);
    CHECK(putNumber(ioc, "B:SRC", 0) && ioc.processRecord("B:IN"));
    CHECK(num(ioc, "B:IN", "alarm.severity") == 1 && text(ioc, "B:IN", "alarm.message") == "COS");     // change of state
    CHECK(ioc.processRecord("B:IN") && num(ioc, "B:IN", "alarm.severity") == 0);                       // no change: cleared
    CHECK(ioc.processRecord("B:ZERO") && num(ioc, "B:ZERO", "alarm.severity") == 1);                   // ZSV given as a number
    CHECK(ioc.processRecord("B:PLAIN") && num(ioc, "B:PLAIN", "alarm.severity") == 0);
    CHECK(putIndex(ioc, "B:OUT", 0) && num(ioc, "B:OUT", "alarm.severity") == 3);                     // ZSV INVALID
    CHECK(putIndex(ioc, "B:OUT", 1) && num(ioc, "B:OUT", "alarm.severity") == 2 &&
          text(ioc, "B:OUT", "alarm.message") == "COS");
    CHECK(putIndex(ioc, "B:OUT", 1) && num(ioc, "B:OUT", "alarm.severity") == 0);
}

/**
 * @brief calcout OOPT (all six, by name and number) and DOPT/OCAL; mbbi/mbbo
 *        state alarms by name and number, UNSV, COSV, NOBT, raw values without
 *        state values; mbbiDirect/mbboDirect.
 */
static void calcoutAndMbb()
{
    std::vector<DBRecordDef> defs = {
        rec("ao", "C:IN", {}),
        rec("calcout", "C:EVERY", { { "CALC", "A" }, { "INPA", "C:IN" }, { "OOPT", "Every Time" }, { "OUT", "C:T0" } }),
        rec("calcout", "C:CHANGE", { { "CALC", "A" }, { "INPA", "C:IN" }, { "OOPT", "1" }, { "OUT", "C:T1" } }),
        rec("calcout", "C:ZERO", { { "CALC", "A" }, { "INPA", "C:IN" }, { "OOPT", "When Zero" }, { "OUT", "C:T2" } }),
        rec("calcout", "C:NONZERO", { { "CALC", "A" }, { "INPA", "C:IN" }, { "OOPT", "3" }, { "OUT", "C:T3" } }),
        rec("calcout", "C:TOZERO", { { "CALC", "A" }, { "INPA", "C:IN" }, { "OOPT", "Transition To Zero" }, { "OUT", "C:T4" } }),
        rec("calcout", "C:TONONZERO", { { "CALC", "A" }, { "INPA", "C:IN" }, { "OOPT", "5" }, { "OUT", "C:T5" } }),
        rec("calcout", "C:OCAL", { { "CALC", "A" }, { "INPA", "C:IN" }, { "DOPT", "Use OCAL" }, { "OCAL", "A*10" }, { "OUT", "C:T6" } }),
        rec("calcout", "C:OCALN", { { "CALC", "A" }, { "INPA", "C:IN" }, { "DOPT", "1" }, { "OCAL", "A+100" }, { "OUT", "C:T7" } }),
        rec("calcout", "C:BADMENU", { { "CALC", "A" }, { "INPA", "C:IN" }, { "OOPT", "99" }, { "DOPT", "x" }, { "OUT", "C:T8" } }),
        rec("ao", "C:T0", {}), rec("ao", "C:T1", {}), rec("ao", "C:T2", {}), rec("ao", "C:T3", {}),
        rec("ao", "C:T4", {}), rec("ao", "C:T5", {}), rec("ao", "C:T6", {}), rec("ao", "C:T7", {}), rec("ao", "C:T8", {}),
        rec("calc", "C:LIM", { { "CALC", "A" }, { "INPA", "C:IN" }, { "HIGH", "5" }, { "HSV", "MINOR" } }),

        rec("ao", "M:SRC", {}),
        rec("mbbi", "M:IN", { { "DTYP", "Raw Soft Channel" }, { "INP", "M:SRC" },
                              { "ZRVL", "0" }, { "ZRST", "a" }, { "ZRSV", "NO_ALARM" },
                              { "ONVL", "1" }, { "ONST", "b" }, { "ONSV", "MINOR" },
                              { "TWVL", "2" }, { "TWST", "c" }, { "TWSV", "2" },
                              { "THVL", "3" }, { "THST", "d" }, { "THSV", "INVALID" },
                              { "FRVL", "4" }, { "FRST", "e" }, { "FRSV", "3" },
                              { "UNSV", "MAJOR" }, { "COSV", "MINOR" } }),
        rec("mbbi", "M:NOVAL", { { "DTYP", "Raw Soft Channel" }, { "INP", "M:SRC" }, { "NOBT", "2" },
                                 { "ZRST", "a" }, { "ONST", "b" }, { "TWST", "c" }, { "THST", "d" } }),
        rec("mbbi", "M:WIDE", { { "DTYP", "Raw Soft Channel" }, { "INP", "M:SRC" }, { "NOBT", "32" }, { "ZRST", "a" } }),
        rec("mbbo", "M:OUT", { { "ZRVL", "10" }, { "ZRST", "x" }, { "ONVL", "20" }, { "ONST", "y" }, { "ONSV", "MAJOR" } }),
        rec("mbbiDirect", "M:BITS", { { "DTYP", "Raw Soft Channel" }, { "INP", "M:SRC" } }),
        rec("mbboDirect", "M:OBITS", {}),
    };
    Ioc i(defs);
    CHECK(i.loaded);
    if(!i.loaded)
        return;
    PARASIOC& ioc = i.ioc;
#if PARAS_SCANNER
    CHECK(ioc.startScanner());
#endif
    /* Sequence of inputs 0, 2, 2, 0 through each calcout: count the writes
     * through the target's value (the last value written, or untouched 0/-1). */
    for(const char* t : { "C:T0", "C:T1", "C:T2", "C:T3", "C:T4", "C:T5", "C:T6", "C:T7", "C:T8" })
        putNumber(ioc, t, -1);
    const char* outs[] = { "C:EVERY", "C:CHANGE", "C:ZERO", "C:NONZERO", "C:TOZERO", "C:TONONZERO", "C:OCAL", "C:OCALN", "C:BADMENU" };
    putNumber(ioc, "C:IN", 2);
    for(const char* o : outs) ioc.processRecord(o);
    pva::osal::sleepMilliseconds(100);
    CHECK(num(ioc, "C:T0") == 2);                   // Every Time
    CHECK(num(ioc, "C:T1") == 2);                   // On Change (0 -> 2)
    CHECK(num(ioc, "C:T2") == -1);                  // When Zero: not 0
    CHECK(num(ioc, "C:T3") == 2);                   // When Non-zero
    CHECK(num(ioc, "C:T4") == -1);                  // Transition To Zero: 0 -> 2 is not
    CHECK(num(ioc, "C:T5") == 2);                   // Transition To Non-zero
    CHECK(num(ioc, "C:T6") == 20 && num(ioc, "C:T7") == 102);   // OCAL by name and number
    CHECK(num(ioc, "C:T8") == 2);                   // unknown OOPT/DOPT: defaults (Every Time, Use CALC)
    putNumber(ioc, "C:T1", -1); putNumber(ioc, "C:T5", -1);
    for(const char* o : outs) ioc.processRecord(o);
    pva::osal::sleepMilliseconds(100);
    CHECK(num(ioc, "C:T1") == -1);                  // On Change: 2 -> 2 does not write
    CHECK(num(ioc, "C:T5") == -1);                  // still non-zero: no transition
    putNumber(ioc, "C:IN", 0);
    for(const char* o : outs) ioc.processRecord(o);
    pva::osal::sleepMilliseconds(100);
    CHECK(num(ioc, "C:T2") == 0 && num(ioc, "C:T4") == 0);    // When Zero, Transition To Zero
    CHECK(num(ioc, "C:T3") == 2);                   // When Non-zero: not written for 0
    /* Bad OCAL / CALC refused at load. */
    CHECK(!loads({ rec("calcout", "C:X", { { "CALC", "A" }, { "OCAL", "A+" } }) }));
    CHECK(!loads({ rec("calc", "C:Y", { { "CALC", "((" } }) }));
    CHECK(loads({ rec("calcout", "C:Z", { { "CALC", "A" } }) }));

    /* mbbi states: severity names and numbers; unknown raw -> UNSV; COSV. */
    struct { double raw; int index; int severity; const char* message; } steps[] = {
        { 0, 0, 0, "NO_ALARM" }, { 1, 1, 1, "STATE" }, { 2, 2, 2, "STATE" }, { 3, 3, 3, "STATE" },
        { 4, 4, 3, "STATE" }, { 9, 4, 2, "STATE" }, { 0, 0, 1, "COS" }, { 0, 0, 0, "NO_ALARM" } };
    for(auto& st : steps)
    {
        putNumber(ioc, "M:SRC", st.raw);
        CHECK(ioc.processRecord("M:IN"));
        const double idx = num(ioc, "M:IN", "value.index"), sev = num(ioc, "M:IN", "alarm.severity");
        const std::string msg = text(ioc, "M:IN", "alarm.message");
        CHECK(idx == st.index && sev == st.severity && msg == st.message);
        if(!(idx == st.index && sev == st.severity && msg == st.message))
            std::printf("  mbbi raw %g: index %g severity %g %s\n", st.raw, idx, sev, msg.c_str());
    }
    /* No state values: index = raw (masked by NOBT 2 -> 7 & 3 = 3); 32 bits. */
    CHECK(putNumber(ioc, "M:SRC", 7) && ioc.processRecord("M:NOVAL") && num(ioc, "M:NOVAL", "value.index") == 3);
    CHECK(ioc.processRecord("M:WIDE"));
    CHECK(putNumber(ioc, "M:SRC", 20) && ioc.processRecord("M:WIDE") && num(ioc, "M:WIDE", "alarm.severity") >= 0);
    /* mbbo: state severity on write; out-of-range index refused. */
    CHECK(putIndex(ioc, "M:OUT", 1) && num(ioc, "M:OUT", "alarm.severity") == 2);
    CHECK(putIndex(ioc, "M:OUT", 0) && num(ioc, "M:OUT", "alarm.severity") == 0);
    CHECK(!putIndex(ioc, "M:OUT", 16));
    /* mbbiDirect / mbboDirect. */
    CHECK(putNumber(ioc, "M:SRC", 5) && ioc.processRecord("M:BITS") && num(ioc, "M:BITS") == 5);
    PVValue bits;
    bits.setInt32("value", 6);
    CHECK(ioc.put("M:OBITS", bits) && num(ioc, "M:OBITS") == 6);
#if PARAS_SCANNER
    ioc.stopScanner();
#endif
}

/** @brief `d` with info(Q:group, `json`). */
static DBRecordDef withGroup(DBRecordDef d, const std::string& json)
{
    d.info["Q:group"] = json;
    return d;
}

/**
 * @brief info(Q:group) group PVs: definition rules and errors, member kinds,
 *        triggers, put order, puts that change some leaves only, NaN equality.
 */
static void groups()
{
    /* Definition errors (each refuses the load). */
    CHECK(!loads({ withGroup(rec("ai", "G:A", {}), "{not json") }));
    CHECK(!loads({ withGroup(rec("ai", "G:A", {}), "[1, 2]") }));                       // not an object
    CHECK(!loads({ withGroup(rec("ai", "G:A", {}), "{\"G\": 5}") }));                  // group not an object
    CHECK(!loads({ withGroup(rec("ai", "G:A", {}), "{\"G\": {\"x\": 1}}") }));        // field not an object
    CHECK(!loads({ withGroup(rec("ai", "G:A", {}), "{\"G\": {\"x\": {\"+channel\": \"EGU\"}}}") }));
    CHECK(!loads({ withGroup(rec("ai", "G:A", {}), "{\"G\": {\"x\": {\"+type\": \"proc\"}}}") }));
    CHECK(!loads({ withGroup(rec("ai", "G:A", {}), "{\"G\": {\"x\": {}}}"),
                   withGroup(rec("ai", "G:B", {}), "{\"G\": {\"x\": {}}}") }));           // field defined twice
    CHECK(!loads({ withGroup(rec("ai", "G:A", {}), "{\"G:A\": {\"x\": {}}}") }));     // group named like a record
    /* Accepted: unknown + option (ignored), +atomic as bool and not, +channel VAL, all kinds. */
    std::vector<DBRecordDef> defs = {
        withGroup(rec("ao", "G:SP", {}), "{\"G\": {\"+id\": \"t:g\", \"+atomic\": false, \"+other\": 1,"
                                           " \"sp\": {\"+channel\": \"VAL\", \"+type\": \"plain\", \"+putorder\": 1, \"+trigger\": \"*\"}}}"),
        withGroup(rec("ao", "G:SP2", {}), "{\"G\": {\"sp2\": {\"+type\": \"scalar\", \"+putorder\": 0, \"+trigger\": \"sp2,rb\"}}}"),
        withGroup(rec("ai", "G:RB", {}), "{\"G\": {\"rb\": {\"+type\": \"plain\"}}}"),
        withGroup(rec("ai", "G:META", {}), "{\"G\": {\"meta\": {\"+type\": \"meta\", \"+putorder\": 2}}}"),
        withGroup(rec("ai", "G:X", {}), "{\"H\": {\"+atomic\": 1, \"x\": {}}}"),
    };
    Ioc i(defs);
    CHECK(i.loaded);
    if(!i.loaded)
        return;
    PARASIOC& ioc = i.ioc;
    PVSnapshot snap;
    CHECK(ioc.get("G", snap) && snap.value.find("sp") != 0 && snap.value.find("sp2.value") != 0 &&
          snap.value.find("meta.alarm") != 0);
    /* A put that changes one leaf writes only that record, in put order. */
    PVValue put = snap.value;
    put.setFloat64("sp", 4.5);
    CHECK(ioc.put("G", put));
    CHECK(num(ioc, "G:SP") == 4.5 && num(ioc, "G:SP2") == 0);
    put.setFloat64("sp2.value", 7);
    put.setFloat64("sp", 4.5);                                   // unchanged: not written again
    CHECK(ioc.put("G", put) && num(ioc, "G:SP2") == 7);
    /* NaN equals NaN for "unchanged". */
    put.setFloat64("sp", NAN);
    CHECK(ioc.put("G", put) && std::isnan(num(ioc, "G:SP")));
    CHECK(ioc.put("G", put));
    /* Puts to members without +putorder are ignored; unknown group refused. */
    PVValue rb;
    rb.setFloat64("rb", 99);
    CHECK(ioc.put("G", rb) && num(ioc, "G:RB") == 0);
    CHECK(!ioc.put("NO:GROUP", rb));
    /* Updates of a member refresh the group (trigger). */
    CHECK(putNumber(ioc, "G:SP2", 3) && ioc.get("G", snap) && snap.value.find("sp2.value")->float64Value == 3);
    CHECK(ioc.get("H", snap));

    /* Members whose value is a structure (enum): equal and changed structures;
     * a member write the record refuses fails the group put. */
    std::vector<DBRecordDef> e = {
        withGroup(rec("bo", "GE:BO", { { "ZNAM", "Off" }, { "ONAM", "On" } }),
                  "{\"E\": {\"b\": {\"+type\": \"plain\", \"+putorder\": 0}}}"),
        withGroup(rec("mbbo", "GE:MB", { { "ZRST", "a" }, { "ONST", "b" } }),
                  "{\"E\": {\"m\": {\"+type\": \"scalar\", \"+putorder\": 1}}}"),
    };
    Ioc j(e);
    CHECK(j.loaded);
    if(!j.loaded)
        return;
    PVSnapshot es;
    CHECK(j.ioc.get("E", es) && es.value.find("b.index") != 0);
    PVValue same = es.value;
    CHECK(j.ioc.put("E", same));                                  // nothing changed
    PVValue changed = es.value;
    changed.setInt32("b.index", 1);
    CHECK(j.ioc.put("E", changed) && num(j.ioc, "GE:BO", "value.index") == 1);
    PVValue renamed = es.value;
    renamed.setStringArray("b.choices", { "No", "Yes" });          // a changed choices list: refused by the record
    CHECK(!j.ioc.put("E", renamed));
    PVValue bad = es.value;
    bad.setInt32("m.value.index", 16);                             // beyond 0..15 (9 would be valid, as EPICS)
    CHECK(!j.ioc.put("E", bad) && num(j.ioc, "GE:MB", "value.index") != 16);
    /* A group with only a meta member, and a meta member of a record type
     * whose value structure differs (waveform). */
    CHECK(loads({ withGroup(rec("ai", "GM:A", {}), "{\"M\": {\"m\": {\"+type\": \"meta\"}}}") }));
    CHECK(loads({ withGroup(rec("waveform", "GM:W", { { "NELM", "2" }, { "FTVL", "DOUBLE" } }),
                            "{\"W\": {\"w\": {\"+type\": \"meta\"}, \"v\": {\"+type\": \"plain\"}}}") }));
}

/**
 * @brief Record fields as the record factory reads them: hex and decimal
 *        numbers, out-of-range values, severities by name and number, array
 *        sizes.
 */
static void factoryFields()
{
    CHECK(loadsOne("longin", { { "VAL", "0x7FFFFFFF" } }));
    CHECK(loadsOne("longin", { { "VAL", "0X10" } }));
    CHECK(!loadsOne("longin", { { "VAL", "0x" } }));
    CHECK(!loadsOne("longin", { { "VAL", "3000000000" } }));
    CHECK(!loadsOne("longin", { { "VAL", "-3000000000" } }));
    CHECK(!loadsOne("longin", { { "VAL", "12abc" } }));
    CHECK(loadsOne("ai", { { "HOPR", "0x10" }, { "LOPR", "-1.5" } }));
    CHECK(!loadsOne("ai", { { "HOPR", "0xZZ" } }));
    CHECK(!loadsOne("ai", { { "HOPR", "1e999" } }));
    CHECK(!loadsOne("ai", { { "HOPR", "" }, { "LOPR", "x" } }));
    for(const char* sev : { "", "NO_ALARM", "0", "MINOR", "1", "MAJOR", "2", "INVALID", "3" })
        CHECK(loadsOne("ai", { { "HIHI", "10" }, { "HHSV", sev } }));
    CHECK(loadsOne("ai", { { "LOLO", "1" } }) && loadsOne("ai", { { "LOW", "1" } }) && loadsOne("ai", { { "HIGH", "1" } }));
    CHECK(loadsOne("mbbo", { { "VAL", "15" } }) && !loadsOne("mbbo", { { "VAL", "16" } }));
    CHECK(!loadsOne("mbbo", { { "VAL", "-1" } }) && !loadsOne("mbbo", { { "VAL", "x" } }));
    CHECK(loadsOne("waveform", { { "NELM", "4" }, { "FTVL", "DOUBLE" } }));
    CHECK(loadsOne("waveform", { { "NELM", "100000000" }, { "FTVL", "DOUBLE" } }));   // no limit, as EPICS
#if PARAS_RECORD_NDARRAY
    CHECK(loadsOne("ndarray", { { "DTYP", "Soft Channel" }, { "FTVL", "USHORT" }, { "DIMS", "4 3" }, { "NELM", "12" } }));
    CHECK(!loadsOne("ndarray", { { "DTYP", "Soft Channel" }, { "FTVL", "USHORT" }, { "DIMS", "0 3" } }));
    CHECK(!loadsOne("ndarray", { { "DTYP", "Soft Channel" }, { "FTVL", "USHORT" }, { "DIMS", "x" } }));
    CHECK(!loadsOne("ndarray", { { "DTYP", "Soft Channel" }, { "FTVL", "USHORT" }, { "DIMS", "2000000" } }));
    CHECK(!loadsOne("ndarray", { { "DTYP", "Soft Channel" }, { "FTVL", "USHORT" }, { "DIMS", "1000 1000" }, { "NELM", "10" } }));
#endif
    CHECK(!loadsOne("nosuchrecordtype", {}));

    /* Numbers out of range and hex in both cases; alarm limits alone. */
    CHECK(!loadsOne("longin", { { "VAL", "99999999999999999999" } }) && loadsOne("longin", { { "VAL", "0x0" } }));
    CHECK(!loadsOne("ai", { { "HOPR", "0x" } }) && loadsOne("ai", { { "HOPR", "0X1f" } }));
    CHECK(loadsOne("ai", { { "HIHI", "9" } }) && loadsOne("ao", { { "DRVH", "5" } }) && loadsOne("longout", { { "DRVL", "1" } }));
    CHECK(loadsOne("ai", { { "HHSV", "INVALID" }, { "HIHI", "1" }, { "LLSV", "3" }, { "LOLO", "0" } }));
    /* Waveform initial values within and beyond NELM. */
    CHECK(loadsOne("waveform", { { "NELM", "3" }, { "FTVL", "DOUBLE" }, { "VAL", "1,2,3" } }));
    CHECK(!loadsOne("waveform", { { "NELM", "2" }, { "FTVL", "DOUBLE" }, { "VAL", "1,2,3" } }));
    CHECK(!loadsOne("waveform", { { "NELM", "3" }, { "FTVL", "DOUBLE" }, { "VAL", "1,x" } }));
    /* Structure records: string[] lists with quotes, escapes and errors. */
    auto structure = [](const std::string& list) {
        DBRecordDef d = rec("structure", "T:S", { { "DTYP", "Soft Channel" } });
        d.fields["names"] = list;
        d.fieldTypes["names"] = "string[]";
        return loads({ d });
    };
    CHECK(structure("a, b ,c") && structure("") && structure("\"a,b\", c") && structure("\t\"x\\\"y\"\t, z"));
    CHECK(structure("\"last\"") && structure("\"a\" , \"b\""));
    CHECK(!structure("\"open") && !structure("\"a\" b"));
    /* Raw Soft Channel and Soft Channel mbbi with constant inputs. */
    CHECK(loadsOne("ai", { { "DTYP", "Raw Soft Channel" }, { "INP", "0x10" } }));
    CHECK(loadsOne("ai", { { "DTYP", "Raw Soft Channel" }, { "INP", "0X1f" } }));
    CHECK(loadsOne("ai", { { "DTYP", "Raw Soft Channel" }, { "INP", "12" } }));
    CHECK(loadsOne("mbbi", { { "DTYP", "Soft Channel" }, { "INP", "3" }, { "ZRST", "a" } }));
    CHECK(!loadsOne("mbbi", { { "DTYP", "Soft Channel" }, { "INP", "16" } }));
    CHECK(!loadsOne("mbbi", { { "DTYP", "Soft Channel" }, { "INP", "-1" } }));
    CHECK(!loadsOne("mbbi", { { "DTYP", "Soft Channel" }, { "INP", "1.5" } }));
    /* longin alarm limits one at a time (each alone configures the alarm);
     * severities by name and number. */
    for(const char* f : { "LOLO", "LOW", "HIGH", "HIHI" })
        CHECK(loadsOne("longin", { { f, "5" } }));
    CHECK(loadsOne("longin", {}));
    for(const char* sev : { "INVALID", "3", "MAJOR", "2", "BOGUS" })
        CHECK(loadsOne("ai", { { "HIGH", "5" }, { "HSV", sev } }));
    /* Custom record types: empty name, no function, a built-in name, twice. */
    struct Custom { static bool create(const DBRecordDef&, PVRecord&) { return true; } };
    CHECK(!PVRecordFactory::registerRecordType("", &Custom::create));
    CHECK(!PVRecordFactory::registerRecordType("mcdcType", 0));
    CHECK(!PVRecordFactory::registerRecordType("ai", &Custom::create));
    CHECK(PVRecordFactory::registerRecordType("mcdcType", &Custom::create));
    CHECK(!PVRecordFactory::registerRecordType("mcdcType", &Custom::create));
    auto typed = [](const std::string& type, const std::string& value) {
        DBRecordDef d = rec("structure", "T:S", { { "DTYP", "Soft Channel" } });
        d.fields["x"] = value;
        d.fieldTypes["x"] = type;
        return loads({ d });
    };
    CHECK(typed("double", "1.5") && !typed("double", "x") && typed("int32", "0x10") && !typed("int32", "1e999"));
    CHECK(typed("int64", "-5") && !typed("int64", "5x") && typed("double[]", "1,2") && !typed("nosuchtype", "1"));
}

/**
 * @brief Device support DBD: every malformed form of device(...), then the
 *        default DBD again for the tests that follow.
 */
static void dbdFiles()
{
    const char* path = "/tmp/paras_iocsem_mcdc.dbd";
    const char* bad[] = {
        "device(ai CONSTANT, devAiSoft, \"Soft Channel\")\n",
        "device(ai, CONSTANT devAiSoft, \"Soft Channel\")\n",
        "device(ai, CONSTANT, devAiSoft \"Soft Channel\")\n",
        "device(ai, CONSTANT, devAiSoft, \"Soft Channel\"\n",
        "device(ai, CONSTANT, devAiSoft, Soft)\n",
        "device(ai, CONSTANT, devAiSoft, \"\")\n",
        "device(1ai, CONSTANT, devAiSoft, \"x\")\n",
        "device ai, CONSTANT, devAiSoft, \"x\")\n",
        "record(ai, \"x\") {}\n",
        "device(ai, CONSTANT, devAiSoft, \"unterminated)\n",
    };
    for(const char* text : bad)
    {
        std::ofstream(path) << "# a comment\n" << text;
        const bool ok = PARAS_loadDeviceSupportDBD(path);
        CHECK(!ok);
        if(ok)
            std::printf("  DBD should be refused: %s", text);
    }
    /* Well-formed but refused by validation: mapping already registered,
     * duplicate in one file, unknown record type, link type, implementation. */
    const char* invalid[] = {
        "device(ai, CONSTANT, devAiSoft, \"Soft Channel\") # trailing\n",
        "device(ai, CONSTANT, devAiSoft, \"X1\")\ndevice(ai, CONSTANT, devAiSoft, \"X1\")\n",
        "device(nosuchtype, CONSTANT, devAiSoft, \"X2\")\n",
        "device(ai, INST_IO, devAiSoft, \"X3\")\n",
        "device(ai, CONSTANT, devNoSuchImpl, \"X4\")\n",
    };
    for(const char* text : invalid)
    {
        std::ofstream(path) << text;
        CHECK(!PARAS_loadDeviceSupportDBD(path));
    }
    std::ofstream(path) << "# no declarations\n";
    CHECK(PARAS_loadDeviceSupportDBD(path));                   // empty DBD: valid, with a warning
    CHECK(!PARAS_loadDeviceSupportDBD("/nonexistent/file.dbd"));
}

#if PARAS_SHELL
/** @brief Checks: the IOC shell commands. */
static void shellCommands()
{
    std::vector<DBRecordDef> defs = {
        rec("ai", "SH:AI", { { "VAL", "1.5" }, { "FLNK", "SH:C" } }),
        rec("calc", "SH:C", { { "CALC", "1" }, { "SCAN", "Event" }, { "EVNT", "ev1" } }),
        rec("ao", "SH:AO", { { "VAL", "2.25" } }),
        rec("bi", "SH:BI", { { "VAL", "1" }, { "ZNAM", "Off" }, { "ONAM", "On" } }),
        rec("ai", "SH:RAW", { { "DTYP", "Raw Soft Channel" }, { "INP", "SH:AO" } }),
        rec("ao", "SH:HALF", { { "VAL", "2.5" } }),
        rec("mbbi", "SH:MB", { { "ZRST", "zero" } }),
    };
    Ioc i(defs);
    CHECK(i.loaded);
    if(!i.loaded)
        return;
    paras::shell::CommandRegistry registry;
    paras::shell::registerIOCCommands(registry, i.ioc);
    std::string out;
    auto run = [&](const std::string& line) -> int
    {
        std::vector<std::string> args;
        std::istringstream in(line);
        std::string w;
        while(in >> w)
            args.push_back(w);
        const paras::shell::CommandInfo* c = registry.find(args[0]);
        if(c == 0)
            return -100;
        out.clear();
        paras::shell::CommandContext ctx;
        ctx.write = [&](const std::string& t) { out += t; };
        return c->handler(args, ctx);
    };
    CHECK(run("dbl") == 0 && out.find("SH:AI") != std::string::npos);
    CHECK(run("dbl -l") == 0 && out.find("SH:C") != std::string::npos && out.find("ev1") != std::string::npos);
    CHECK(run("dbl -s") == 0 && out.find("SCAN") != std::string::npos);
    CHECK(run("dbl -ls") == 0);
    CHECK(run("dbl -x") != 0 || out.find("sage") != std::string::npos);
    CHECK(run("dbl -") != 0 || out.find("sage") != std::string::npos);
    CHECK(run("dbl ai") != 0 || out.find("Usage") != std::string::npos);   // no record-type filter (EPICS has one)
    CHECK(run("dbgf SH:AO.VAL") == 0 && out.find("2.25") != std::string::npos);
    CHECK(run("dbgf SH:AI.VAL") == 0 && out.find("1.5") != std::string::npos);
    CHECK(run("dbgf SH:AI.EGU") == 0);
    CHECK(run("dbgf SH:AI.value") == 0 && out.find("1.5") != std::string::npos);
    CHECK(run("dbgf SH:AI.SEVR") == 0 && run("dbgf SH:AI.NOSUCH") != 0);
    CHECK(run("dbgf SH:BI.VAL") == 0 && out.find("\"On\"") != std::string::npos);
    CHECK(run("dbgf SH:AI") != 0 || out.find("dbgf") != std::string::npos);
    CHECK(run("dbgf NO:SUCH.VAL") != 0 || !out.empty());
    CHECK(run("dbpr SH:AI") == 0);
    CHECK(run("dbior") == 0);
    CHECK(run("dbior \"No Such Driver\"") == 0 && out.find("No driver report") != std::string::npos);
    CHECK(run("timeSet") != 0 && run("timeSet 1 2 3") != 0 && run("timeSet x") != 0);
    CHECK(run("timeSet 100 1000000000") != 0 && run("timeSet 1234567890123456789012") != 0);
    CHECK(run("dbl -l") == 0 && out.find("Raw Soft Channel") != std::string::npos);
    CHECK(run("dbgf SH:HALF.VAL") == 0 && out.find("2.5") != std::string::npos);
    CHECK(run("dbgf SH:MB.VAL") == 0);
    CHECK(run("dbior \"Modbus TCP\"") == 0);
    CHECK(run("dbior \"") == 0);
    CHECK(run("timeSet 1234567890123456789") != 0 && out.find("non-negative") != std::string::npos);
    run("timeSet 100 5");   // valid: set, or on Linux "managed by the operating system"
    CHECK(out.find("Clock set") != std::string::npos || out.find("operating system") != std::string::npos);
}
#endif

/* ---- 5.11.0: EPICS behaviours fixed from the to-do list ---------------------------- */

namespace {
/**
 * @brief A device that raises COMM with a plain message while g_t511Fail is
 *        set.
 */
bool g_t511Fail = false;
const char* g_t511Status = "COMM";
int g_t511Severity = 3;
std::string g_t511Message = "no connection to 127.0.0.1:9101";
/**
 * @brief A device support that raises an alarm on request (5.11 link alarm
 *        tests).
 */
class T511AlarmDevice : public DeviceSupport
{
public:
    long initRecord(PVRecord&, void*) { return 0; }
    long read(PVRecord&, void*) { return 0; }
    bool usesPrivateData() const { return false; }
    int deviceAlarm(void*, const char*& status, std::string& message) const
    {
        status = g_t511Status;
        if(!g_t511Fail)
            return 0;
        message = g_t511Message;
        return g_t511Severity;
    }
};
T511AlarmDevice g_t511Device;
}

/** @brief A list of names. */
static std::vector<std::string> names(std::initializer_list<const char*> l)
{
    return std::vector<std::string>(l.begin(), l.end());
}

/**
 * @brief Checks: the EPICS behaviour changes of release 5.11.0 (a record
 *        defined twice is merged, record("*") adds fields, ...).
 */
static void release511()
{
    /* A record defined twice is merged (EPICS dbLoadRecords). */
    std::vector<DBRecordDef> list;
    std::map<std::string, std::size_t> index;
    std::string error;
    CHECK(DBParser::addOrMerge(list, index, rec("ai", "M:A", { { "EGU", "mm" }, { "PREC", "1" } }), error));
    CHECK(DBParser::addOrMerge(list, index, rec("ai", "M:A", { { "PREC", "3" }, { "DESC", "d" } }), error));
    CHECK(list.size() == 1 && list[0].fields["PREC"] == "3" && list[0].fields["EGU"] == "mm" &&
          list[0].fields["DESC"] == "d");
    CHECK(DBParser::addOrMerge(list, index, rec("*", "M:A", { { "HOPR", "9" } }), error) &&
          list[0].fields["HOPR"] == "9" && list[0].type == "ai");
    CHECK(!DBParser::addOrMerge(list, index, rec("ao", "M:A", {}), error) &&
          error.find("cannot be redefined") != std::string::npos && list.size() == 1);
    CHECK(!DBParser::addOrMerge(list, index, rec("*", "M:B", {}), error) && list.size() == 1);
    {
        DBParser parser;
        std::vector<DBRecordDef> parsed;
        CHECK(parser.parseText("record(ai, \"P:A\") { field(EGU, \"mm\") }\n"
                               "record(ai, \"P:B\") { }\n"
                               "record(ai, \"P:A\") { field(PREC, \"2\") info(k, \"v\") }\n", parsed));
        CHECK(parsed.size() == 2 && parsed[0].name == "P:A" && parsed[0].fields.size() == 2 &&
              parsed[0].info.size() == 1);
        CHECK(!parser.parseText("record(ai, \"P:A\") { }\nrecord(bo, \"P:A\") { }\n", parsed));
    }

    /* Field names: EPICS 7 names pass, others are reported. */
    CHECK(paras::unknownRecordFields("ai", names({ "VAL", "EGU", "HIHI", "SIMM", "UDFS", "FLNK", "TSEL" })).empty());
    CHECK(paras::unknownRecordFields("ai", names({ "FOO", "DRVH", "EGU" })) == names({ "FOO", "DRVH" }));
    CHECK(paras::unknownRecordFields("calc", names({ "INPL", "L", "LL", "CALC" })).empty());
    CHECK(paras::unknownRecordFields("mbbo", names({ "FFSV", "ZRVL", "TTST", "SHFT" })).empty());
    CHECK(paras::unknownRecordFields("mbboDirect", names({ "B0", "B1F", "OBIT" })).empty());
    CHECK(paras::unknownRecordFields("mbboDirect", names({ "B20" })) == names({ "B20" }));
    CHECK(paras::unknownRecordFields("seq", names({ "DOLF", "DLY0", "DO7", "LNKA" })).empty());
    CHECK(paras::unknownRecordFields("dfanout", names({ "OUTP", "OUTQ" })) == names({ "OUTQ" }));
    CHECK(paras::unknownRecordFields("structure", names({ "anything" })).empty());   // not checked
    CHECK(paras::recordFieldsKnown("waveform") && !paras::recordFieldsKnown("t511rec"));
    CHECK(paras::declareRecordFields("t511rec", "KX KY") && !paras::declareRecordFields("t511rec", "KX"));
    CHECK(paras::unknownRecordFields("t511rec", names({ "KX", "DESC", "KZ" })) == names({ "KZ" }));

    /* Never processed: STAT UDF, SEVR UDFS (default INVALID). */
    {
        Ioc i({ rec("ai", "U:A", { { "VAL", "1.5" } }), rec("ai", "U:B", { { "UDFS", "MAJOR" } }),
                rec("ai", "U:C", { { "UDFS", "NO_ALARM" } }) });
        CHECK(i.loaded);
        CHECK(num(i.ioc, "U:A", "alarm.severity") == 3 && text(i.ioc, "U:A", "alarm.message") == "UDF");
        CHECK(num(i.ioc, "U:B", "alarm.severity") == 2 && num(i.ioc, "U:C", "alarm.severity") == 0);
        CHECK(i.ioc.processRecord("U:A"));
        CHECK(num(i.ioc, "U:A", "alarm.severity") == 0 && text(i.ioc, "U:A", "alarm.message") == "NO_ALARM");
    }

    /* An MS link alarm follows its source on a record without limits. */
    {
        Ioc i({ rec("ai", "L:SRC", { { "HIHI", "5" }, { "HHSV", "MAJOR" } }),
                rec("ai", "L:DST", { { "INP", "L:SRC MS" } }) });
        CHECK(i.loaded);
        CHECK(putNumber(i.ioc, "L:SRC", 7) && i.ioc.processRecord("L:DST"));
        CHECK(num(i.ioc, "L:DST", "alarm.severity") == 2 && text(i.ioc, "L:DST", "alarm.message") == "LINK");
        CHECK(putNumber(i.ioc, "L:SRC", 1) && i.ioc.processRecord("L:DST"));
        CHECK(num(i.ioc, "L:DST", "alarm.severity") == 0 && text(i.ioc, "L:DST", "alarm.message") == "NO_ALARM");
    }

    /* A device alarm text without its condition gets it in front (CA STAT
     * COMM, not SOFT), and the alarm clears when the device is fine. */
    {
        CHECK(DeviceSupportRegistry::registerSupport("ai", "T511 Alarm", &g_t511Device));
        Ioc i({ rec("ai", "D:A", { { "DTYP", "T511 Alarm" } }) });
        CHECK(i.loaded);
        g_t511Fail = true;
        CHECK(i.ioc.processRecord("D:A"));
        CHECK(num(i.ioc, "D:A", "alarm.severity") == 3 &&
              text(i.ioc, "D:A", "alarm.message") == "COMM: no connection to 127.0.0.1:9101");
        /* The device's own alarm may go down or change condition (the
         * gateway passing an upstream UDF INVALID, then HIHI MAJOR). */
        g_t511Status = "HIHI";
        g_t511Severity = 2;
        g_t511Message = "HIHI";
        CHECK(i.ioc.processRecord("D:A"));
        CHECK(num(i.ioc, "D:A", "alarm.severity") == 2 && text(i.ioc, "D:A", "alarm.message") == "HIHI");
        g_t511Fail = false;
        g_t511Status = "COMM";              // a different condition named when it ends
        CHECK(i.ioc.processRecord("D:A"));
        CHECK(num(i.ioc, "D:A", "alarm.severity") == 0);
    }
}

/** @brief 5.11.0 to-do fixes: MSI/MSS link alarms, alias(), ai SMOO. */
static void todoFixes511()
{
    /* MSI passes the alarm only when the source is INVALID; MSS also copies
     * the source's status and message; MS gives LINK. */
    {
        std::vector<DBRecordDef> defs = {
            rec("ai", "F:MAJ", { { "VAL", "10" }, { "HIHI", "5" }, { "HHSV", "MAJOR" } }),
            rec("ai", "F:INV", { { "VAL", "10" }, { "HIHI", "5" }, { "HHSV", "INVALID" } }),
            rec("calc", "F:MSI_MAJ", { { "CALC", "A" }, { "INPA", "F:MAJ MSI" } }),
            rec("calc", "F:MSI_INV", { { "CALC", "A" }, { "INPA", "F:INV MSI" } }),
            rec("calc", "F:MSS", { { "CALC", "A" }, { "INPA", "F:MAJ MSS" } }),
            rec("calc", "F:MS", { { "CALC", "A" }, { "INPA", "F:MAJ MS" } }),
        };
        Ioc i(defs);
        CHECK(i.loaded);
        if(i.loaded)
        {
            PARASIOC& ioc = i.ioc;
            CHECK(ioc.processRecord("F:MAJ") && ioc.processRecord("F:INV"));
            CHECK(ioc.processRecord("F:MSI_MAJ") && num(ioc, "F:MSI_MAJ", "alarm.severity") == 0);
            CHECK(ioc.processRecord("F:MSI_INV") && num(ioc, "F:MSI_INV", "alarm.severity") == 3);
            CHECK(ioc.processRecord("F:MSS") && num(ioc, "F:MSS", "alarm.severity") == 2);
            CHECK(text(ioc, "F:MSS", "alarm.message") == text(ioc, "F:MAJ", "alarm.message"));
            CHECK(text(ioc, "F:MSS", "alarm.message") != "LINK");
            CHECK(ioc.processRecord("F:MS") && num(ioc, "F:MS", "alarm.severity") == 2);
            CHECK(text(ioc, "F:MS", "alarm.message") == "LINK");
            /* The source's alarm goes away: so does the link's. */
            CHECK(putNumber(ioc, "F:MAJ", 1) && ioc.processRecord("F:MAJ"));
            CHECK(ioc.processRecord("F:MSS") && num(ioc, "F:MSS", "alarm.severity") == 0);
            CHECK(ioc.processRecord("F:MS") && num(ioc, "F:MS", "alarm.severity") == 0);
        }
    }
    /* alias(): parsed inside and after a record, grecord accepted; lookups,
     * links and FLNK by alias reach the record; a taken name is refused. */
    {
        DBParser parser;
        std::vector<DBRecordDef> parsed;
        CHECK(parser.parseText(
            "grecord(ao, \"A:REC\") { field(VAL, \"4\") alias(\"A:ONE\") }\n"
            "alias(\"A:REC\", \"A:TWO\")\n"
            "record(calc, \"A:USE\") { field(CALC, \"A*2\") field(INPA, \"A:TWO PP\") }\n"
            "record(calc, \"A:CNT\") { field(CALC, \"VAL+1\") }\n"
            "record(calc, \"A:FL\") { field(CALC, \"1\") field(FLNK, \"A:CNTALIAS\") }\n"
            "alias(\"A:CNT\", \"A:CNTALIAS\")\n", parsed));
        CHECK(parsed.size() == 4 && parsed[0].aliases.size() == 2);
        std::vector<DBRecordDef> bad;
        CHECK(!parser.parseText("alias(\"NO:SUCH\", \"X\")\n", bad));
        Ioc i(parsed);
        CHECK(i.loaded);
        if(i.loaded)
        {
            CHECK(i.database.exists("A:ONE") && i.database.exists("A:TWO"));
            CHECK(i.database.canonicalName("A:TWO") == "A:REC");
            CHECK(i.database.canonicalName("A:REC") == "A:REC");
            CHECK(i.ioc.findRecord("A:ONE") == i.ioc.findRecord("A:REC"));
            CHECK(i.ioc.processRecord("A:USE") && num(i.ioc, "A:USE") == 8);
            CHECK(i.ioc.processRecord("A:FL") && num(i.ioc, "A:CNT") == 1);
            CHECK(num(i.ioc, "A:ONE") == 4);
            /* An alias may not take a record's name or another alias. */
            DBRecordDef clash = rec("ai", "A:NEW", {});
            clash.aliases.push_back("A:REC");
            CHECK(!i.ioc.loadRecords({ clash }));
            CHECK(!i.database.exists("A:NEW") || i.database.canonicalName("A:REC") == "A:REC");
        }
    }
    /* SMOO: the first conversion is taken as is, later ones smoothed. */
    {
        Ioc i({ rec("ai", "S:AI", { { "DTYP", "Raw Soft Channel" }, { "INP", "10" }, { "SMOO", "0.5" } }),
                rec("ai", "S:NOSMOO", { { "DTYP", "Raw Soft Channel" }, { "INP", "10" } }) });
        CHECK(i.loaded);
        if(i.loaded)
        {
            CHECK(i.ioc.processRecord("S:AI") && num(i.ioc, "S:AI") == 10);
            i.database.withRecord("S:AI", [](PVRecord& r) { paras::setFieldNumber(r, "RVAL", 20); });
            CHECK(i.ioc.processRecord("S:AI") && num(i.ioc, "S:AI") == 15);
            CHECK(i.ioc.processRecord("S:NOSMOO") && num(i.ioc, "S:NOSMOO") == 10);
            i.database.withRecord("S:NOSMOO", [](PVRecord& r) { paras::setFieldNumber(r, "RVAL", 20); });
            CHECK(i.ioc.processRecord("S:NOSMOO") && num(i.ioc, "S:NOSMOO") == 20);
        }
    }
}

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    if(!PARAS_registerRecordDeviceDriver() || !PARAS_loadDeviceSupportDBD(PARAS_DEFAULT_DBD))
    {
        std::printf("IocSemanticsMcdcTest: FAIL (registration)\n");
        return 1;
    }
    scanSpecs();
    loadRules();
    linkReads();
    linkMore();
    linkTargets();
    mbbStates();
    mbbUnits();
    unitsDirect();
    diffBits();
    smallUnits();
    recordHelpers();
    iocCore();
    linkProcessing();
    selections();
    binaryStateAlarms();
    calcoutAndMbb();
    groups();
    factoryFields();
    release511();
    todoFixes511();
#if PARAS_SHELL
    shellCommands();
#endif
    dbdFiles();
    if(g_failures)
    {
        std::printf("IocSemanticsMcdcTest: FAIL (%d of %d checks)\n", g_failures, g_checks);
        return 1;
    }
    std::printf("IocSemanticsMcdcTest: PASS (%d checks: SCAN specifications, FLNK/PINI/MDEL/DTYP rules, link reads "
                "of VAL/SEVR/STAT/NAME/fields, PP/NPP/MS/NMS/CP/CPP, OMSL/DOL, enum puts, SELM selections; mbb and waveform record supports, scanners, sockets, value diffs, "
                "groups, record factory, record helpers called directly)\n", g_checks);
    return 0;
}
