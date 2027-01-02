// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file EpicsFieldNames.cpp
 * @brief The field names EPICS 7 gives each record type (dbCommon plus the
 *        type's own fields, from the base .dbd files). dbLoadRecords checks
 *        every field a .db sets against this table, as EPICS does, and stops at
 *        an unknown one.
 *
 * App record types add their names with declareRecordFields().
 */
#include "EpicsFieldNames.h"

#include "OSALMutex.h"

#include <map>
#include <memory>
#include <set>
#include <sstream>

namespace paras {

namespace {

typedef std::set<std::string> Names;

/** @brief Add the space-separated field names in `text` to `n`. */
void words(Names& n, const char* text)
{
    std::istringstream in(text);
    std::string w;
    while(in >> w)
        n.insert(w);
}

/**
 * @brief prefix + each of `chars` + suffix: "INP" "ABCDEFGHIJKL" "" ->
 *        INPA..INPL
 */
void each(Names& n, const char* prefix, const char* chars, const char* suffix = "")
{
    for(const char* c = chars; *c; ++c)
        n.insert(std::string(prefix) + *c + suffix);
}

const char* const kCommon =
    "NAME DESC ASG SCAN PINI PHAS EVNT TSE TSEL DTYP DISV DISA SDIS MLOK MLIS BKLNK DISP "
    "PROC STAT SEVR AMSG NSTA NSEV NAMSG ACKS ACKT DISS LCNT PACT PUTF RPRO ASP PPN PPNR "
    "SPVT RSET DSET DPVT RDES LSET PRIO TPRO BKPT UDF UDFS TIME UTAG FLNK";
const char* const kSimIn = "SIOL SVAL SIML SIMM SIMS OLDSIMM SSCN SDLY SIMPVT";
const char* const kSimOut = "SIOL SIML SIMM SIMS OLDSIMM SSCN SDLY SIMPVT";
const char* const kLimits = "HIHI LOLO HIGH LOW HHSV LLSV HSV LSV HYST LALM ALST MLST ADEL MDEL";
const char* const kStates = "ZR ON TW TH FR FV SX SV EI NI TE EL TV TT FT FF";

/**
 * @brief The 16 state fields of mbbi/mbbo: ZRVL..FFVL (values), ZRST..FFST
 *        (names), ZRSV..FFSV (severities).
 */
void states(Names& n)
{
    std::istringstream in(kStates);
    std::string s;
    while(in >> s)
    {
        n.insert(s + "VL");
        n.insert(s + "ST");
        n.insert(s + "SV");
    }
}

/** @brief The 32 bit fields of mbbiDirect/mbboDirect: B0..B9, BA..BV. */
void bits(Names& n)
{
    each(n, "B", "0123456789ABCDEF");
    each(n, "B1", "0123456789ABCDEF");
}

typedef std::map<std::string, Names> Table;

/**
 * @brief The EPICS field names of each record type (VAL INP EGU HOPR ...), as
 *        dbpr, dbgf and CA use them.
 */
Table makeTable()
{
    Table t;
    Names& ai = t["ai"];
    words(ai, "VAL INP PREC LINR EGUF EGUL EGU HOPR LOPR AOFF ASLO SMOO AFTC AFVL ESLO EOFF ROFF "
              "PBRK INIT LBRK RVAL ORAW");
    words(ai, kLimits); words(ai, kSimIn);

    Names& ao = t["ao"];
    words(ao, "VAL OVAL OUT OROC DOL OMSL OIF PREC LINR EGUF EGUL EGU DRVH DRVL HOPR LOPR AOFF ASLO "
              "EOFF ESLO RVAL ORAW ROFF RBV ORBV PVAL PBRK INIT LBRK IVOA IVOV OMOD");
    words(ao, kLimits); words(ao, kSimOut);

    Names& bi = t["bi"];
    words(bi, "VAL INP ZSV OSV COSV ZNAM ONAM RVAL ORAW MASK LALM MLST AFTC AFVL");
    words(bi, kSimIn);

    Names& bo = t["bo"];
    words(bo, "VAL OMSL DOL OUT HIGH ZNAM ONAM RVAL ORAW MASK RPVT WDPT ZSV OSV COSV RBV ORBV MLST "
              "LALM IVOA IVOV");
    words(bo, kSimOut);

    Names& li = t["longin"];
    words(li, "VAL INP EGU HOPR LOPR AFTC AFVL");
    words(li, kLimits); words(li, kSimIn);

    Names& lo = t["longout"];
    words(lo, "VAL OUT DOL OMSL EGU DRVH DRVL HOPR LOPR IVOA IVOV OOPT OOCH PVAL OUTV");
    words(lo, kLimits); words(lo, kSimOut);

    Names& mbbi = t["mbbi"];
    words(mbbi, "VAL NOBT INP UNSV COSV RVAL ORAW MASK MLST LALM SDEF SHFT AFTC AFVL");
    states(mbbi); words(mbbi, kSimIn);

    Names& mbbo = t["mbbo"];
    words(mbbo, "VAL DOL OMSL NOBT OUT UNSV COSV RVAL ORAW RBV ORBV MASK MLST LALM SDEF SHFT IVOA IVOV");
    states(mbbo); words(mbbo, kSimOut);

    Names& mbbiD = t["mbbiDirect"];
    words(mbbiD, "VAL NOBT INP RVAL ORAW MASK MLST SHFT");
    bits(mbbiD); words(mbbiD, kSimIn);

    Names& mbboD = t["mbboDirect"];
    words(mbboD, "VAL OMSL NOBT DOL OUT RVAL ORAW RBV ORBV MASK MLST SHFT IVOA IVOV OBIT");
    bits(mbboD); words(mbboD, kSimOut);

    Names& si = t["stringin"];
    words(si, "VAL OVAL INP MPST APST");
    words(si, kSimIn);

    Names& so = t["stringout"];
    words(so, "VAL OVAL DOL OMSL OUT MPST APST IVOA IVOV");
    words(so, kSimOut);

    Names& calc = t["calc"];
    words(calc, "VAL CALC EGU PREC HOPR LOPR AFTC AFVL RPCL");
    words(calc, kLimits);
    each(calc, "INP", "ABCDEFGHIJKL");
    each(calc, "", "ABCDEFGHIJKL");
    each(calc, "L", "ABCDEFGHIJKL");

    Names& calcout = t["calcout"];
    calcout = calc;
    words(calcout, "OUT OUTV OOPT ODLY DOPT OCAL OEVT EPVT IVOA IVOV OVAL CLCV OCLV DLYA POVL PVAL ORPC "
                   "INAV INBV INCV INDV INEV INFV INGV INHV INIV INJV INKV INLV");

    Names& fanout = t["fanout"];
    words(fanout, "VAL SELM SELN SELL OFFS SHFT");
    each(fanout, "LNK", "0123456789ABCDEF");

    Names& dfanout = t["dfanout"];
    words(dfanout, "VAL SELM SELN SELL DOL OMSL EGU PREC HOPR LOPR OFFS SHFT");
    words(dfanout, kLimits);
    each(dfanout, "OUT", "ABCDEFGHIJKLMNOP");

    Names& seq = t["seq"];
    words(seq, "VAL SELM SELN SELL OFFS SHFT OLDN PREC");
    each(seq, "DLY", "0123456789ABCDEF");
    each(seq, "DOL", "0123456789ABCDEF");
    each(seq, "DO", "0123456789ABCDEF");
    each(seq, "LNK", "0123456789ABCDEF");

    Names& wf = t["waveform"];
    words(wf, "VAL RARM PREC INP EGU HOPR LOPR NELM FTVL BUSY NORD BPTR MPST APST HASH");
    words(wf, kSimIn);

    Names& aao = t["aao"];
    words(aao, "VAL PREC OUT DOL OMSL EGU HOPR LOPR NELM FTVL NORD BPTR MPST APST HASH");
    words(aao, kSimOut);

    for(Table::iterator it = t.begin(); it != t.end(); ++it)
        words(it->second, kCommon);
    return t;
}

/**
 * @brief The field table and its mutex (record types added at run time are
 *        added to it).
 */
struct State
{
    /** @brief The built-in table of the EPICS record types. */
    State() : table(makeTable()), mutex(pva::osal::createMutex()) {}
    Table table;
    std::unique_ptr<pva::osal::IMutex> mutex;
};

/** @brief The one table of the process, made on first use. */
State& state()
{
    static State s;
    return s;
}

} // namespace

bool declareRecordFields(const std::string& type, const std::string& fields)
{
    State& s = state();
    pva::osal::LockGuard guard(*s.mutex);
    if(s.table.count(type) != 0)
        return false;
    Names& n = s.table[type];
    words(n, fields.c_str());
    words(n, kCommon);
    return true;
}

bool recordFieldsKnown(const std::string& type)
{
    State& s = state();
    pva::osal::LockGuard guard(*s.mutex);
    return s.table.count(type) != 0;
}

/**
 * @brief True when record type `type` has field `field`, or when the type is
 *        not known (then nothing is checked).
 */
bool isRecordField(const std::string& type, const std::string& field)
{
    State& s = state();
    pva::osal::LockGuard guard(*s.mutex);
    Table::const_iterator it = s.table.find(type);
    return it == s.table.end() || it->second.count(field) != 0;
}

std::vector<std::string> unknownRecordFields(const std::string& type,
                                             const std::vector<std::string>& fields)
{
    std::vector<std::string> out;
    State& s = state();
    pva::osal::LockGuard guard(*s.mutex);
    Table::const_iterator it = s.table.find(type);
    if(it == s.table.end())
        return out;
    for(std::size_t i = 0; i < fields.size(); ++i)
        if(it->second.count(fields[i]) == 0)
            out.push_back(fields[i]);
    return out;
}

} // namespace paras
