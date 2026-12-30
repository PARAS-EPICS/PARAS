// SPDX-License-Identifier: LicenseRef-PARAS
/*
 * bpm support module: the record type "bpm" (BpmRecordSupport) and its two
 * device supports, "Soft Channel" (DevBpmSoft) and "BPM Sim" (DevBpmSim).
 * The DTYP names are in bpmSupport.dbd, which st.cmd loads after the module
 * is added.
 *
 * An IOC uses it with:
 *   PARAS_USE_MODULE(bpm);
 *   ioc.addModule(PARAS_MODULE_REF(bpm));
 */
#include "ParasModule.h"
#include "BpmRecordSupport.h"
#include "DevBpmSim.h"
#include "DevBpmSoft.h"

#ifndef APP_VERSION
#define APP_VERSION "0.0.0"
#endif

static BpmRecordSupport s_bpmRecord;
static DevBpmSoft s_bpmSoft;
static DevBpmSim s_bpmSim;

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
    return module.recordType("bpm", &BpmRecordSupport::createRecord, &s_bpmRecord, fields) &&
           module.deviceSupport("devBpmSoft", &s_bpmSoft) &&
           module.deviceSupport("devBpmSim", &s_bpmSim);
}
