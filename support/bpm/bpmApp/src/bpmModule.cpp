// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file bpmModule.cpp
 * @brief bpm support module: the record type "bpm" (BpmRecordSupport) and its
 *        two device supports, "Soft Channel" (DevBpmSoft) and "BPM Sim"
 *        (DevBpmSim).
 *
 * The DTYP names are in bpmSupport.dbd, which st.cmd loads after the module is
 * added.
 *
 * An IOC uses it with:
 *   PARAS_USE_MODULE(bpm);
 *   ioc.addModule(PARAS_MODULE_REF(bpm));
 */
// How a support module works (the PARAS equivalent of an EPICS .dbd plus its
// registrar functions):
//   - PARAS_MODULE(name, version) defines a function that the IOC calls once,
//     when the IOC program adds the module (ioc.addModule), before st.cmd runs.
//   - Inside it, `module` registers what this module brings: record types
//     (module.recordType) and device supports (module.deviceSupport).
//   - A device support is registered under an implementation name
//     ("devBpmSoft"); the .dbd line device(bpm, CONSTANT, devBpmSoft, "Soft Channel")
//     then gives it the DTYP name a .db file uses. The same split as EPICS:
//     code knows the implementation, the .dbd chooses the user-facing name.
#include "ParasModule.h"
#include "BpmRecordSupport.h"
#include "DevBpmSim.h"
#include "DevBpmSoft.h"

// APP_VERSION normally comes from the App's Makefile (the TOP's version); this
// fallback only keeps the file compiling on its own.
#ifndef APP_VERSION
#define APP_VERSION "0.0.0"
#endif

/**
 * @brief One object of each support class for the whole IOC.
 *
 * They hold no per-record state: anything a record needs is kept in the record
 * itself or in the "private data" a device support creates for each record.
 */
static BpmRecordSupport s_bpmRecord;
static DevBpmSoft s_bpmSoft;
static DevBpmSim s_bpmSim;

/**
 * @brief Module bpm: the bpm record type (its PV structure, fields and record
 *        support) and its device supports.
 */
PARAS_MODULE(bpm, APP_VERSION)
{
    /* A new record type needs its PV structure (create function) and its
     * behaviour (record support); then the device supports for it. */
    /* The fields a bpm record has (dbCommon is added): a .db that sets any
     * other field fails to load, as in EPICS. */
    static const char* const fields =
        "VAL INP EGU PREC HOPR LOPR HIHI HIGH LOW LOLO HHSV HSV LSV LLSV HYST ADEL MDEL "   // as ai
        "KX KY XOFF YOFF SMIN NBSV XLIM YLIM PLSV "                                       // bpm settings
        "A B C D X Y SUM Q VALID BALM SEQ "                                               // run time
        "SIMX SIMY SIMI SIMA SIMF";                                                       // BPM Sim
    // recordType(name, create, support, fields):
    //   name     the record type a .db names in record(bpm, "...")
    //   create   builds the PV structure of a new record from its .db definition
    //   support  the behaviour: initRecord(), process(), write()
    //   fields   the field names a .db may set; anything else is an error
    // Each call returns false on failure (for example a name already taken), and
    // && stops at the first failure, so the IOC refuses to start with a half
    // registered module.
    return module.recordType("bpm", &BpmRecordSupport::createRecord, &s_bpmRecord, fields) &&
           module.deviceSupport("devBpmSoft", &s_bpmSoft) &&
           module.deviceSupport("devBpmSim", &s_bpmSim);
}
