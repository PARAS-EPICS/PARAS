// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file PARASRegisterRecordDeviceDriver.cpp
 * @brief Registration of the compiled-in record and device support.
 *
 * Which components exist is decided at build time (config/paras.config ->
 * generated paras_config.h). Each block below is compiled only when its
 * option is 1, matching the sources components.mk adds to the build and the
 * device() lines it writes into the generated parasSupport.dbd.
 */
#include "PARASRegisterRecordDeviceDriver.h"
#include "paras_config.h"

#include "RecordSupportRegistry.h"
#include "DeviceImplementationRegistry.h"

#if PARAS_RECORD_AI
#include "AiRecordSupport.h"
#endif
#if PARAS_RECORD_AO || PARAS_RECORD_LONGOUT || PARAS_RECORD_STRINGOUT
#include "OutputRecordSupport.h"
#endif
#if PARAS_RECORD_BI
#include "BiRecordSupport.h"
#endif
#if PARAS_RECORD_BO
#include "BoRecordSupport.h"
#endif
#if PARAS_RECORD_LONGIN || PARAS_RECORD_STRINGIN
#include "ScalarRecordSupport.h"
#endif
#if PARAS_RECORD_WAVEFORM || PARAS_RECORD_AAO
#include "WaveformRecordSupport.h"
#endif
#if PARAS_RECORD_STRUCTURE || PARAS_RECORD_STRUCTURE_ARRAY
#include "GenericRecordSupport.h"
#endif

#if PARAS_RECORD_NDARRAY
#include "NDArrayRecordSupport.h"
#endif
#if PARAS_DEVICE_AI_STREAM || PARAS_DEVICE_AO_STREAM || PARAS_DEVICE_BI_STREAM || PARAS_DEVICE_BO_STREAM || PARAS_DEVICE_LONGIN_STREAM || PARAS_DEVICE_LONGOUT_STREAM || PARAS_DEVICE_MBBI_STREAM || PARAS_DEVICE_MBBO_STREAM || PARAS_DEVICE_STRINGIN_STREAM || PARAS_DEVICE_STRINGOUT_STREAM
#include "DevStream.h"
#endif
#if PARAS_DEVICE_AI_DRIVER || PARAS_DEVICE_AO_DRIVER || PARAS_DEVICE_BI_DRIVER || PARAS_DEVICE_BO_DRIVER || PARAS_DEVICE_LONGIN_DRIVER || PARAS_DEVICE_LONGOUT_DRIVER || PARAS_DEVICE_MBBI_DRIVER || PARAS_DEVICE_MBBO_DRIVER || PARAS_DEVICE_STRINGIN_DRIVER || PARAS_DEVICE_STRINGOUT_DRIVER || PARAS_DEVICE_WAVEFORM_DRIVER || PARAS_DEVICE_AAO_DRIVER
#include "../Driver/DevDriver.h"
#endif
#if PARAS_DEVICE_AI_LLRF || PARAS_DEVICE_AO_LLRF || PARAS_DEVICE_BI_LLRF || PARAS_DEVICE_BO_LLRF || PARAS_DEVICE_LONGIN_LLRF || PARAS_DEVICE_LONGOUT_LLRF || PARAS_DEVICE_WAVEFORM_LLRF || PARAS_DEVICE_NDARRAY_LLRF
#include "../Demo/LLRFController/DevLLRF.h"
#endif
#if PARAS_DEVICE_AI_MODBUS || PARAS_DEVICE_AO_MODBUS || PARAS_DEVICE_BI_MODBUS || PARAS_DEVICE_BO_MODBUS || PARAS_DEVICE_LONGIN_MODBUS || PARAS_DEVICE_LONGOUT_MODBUS || PARAS_DEVICE_MBBI_MODBUS || PARAS_DEVICE_MBBO_MODBUS || PARAS_DEVICE_MBBI_DIRECT_MODBUS || PARAS_DEVICE_MBBO_DIRECT_MODBUS
#include "DevModbus.h"
#endif
#if PARAS_DEVICE_NDARRAY_SOFT
#include "DevNDArraySoft.h"
#endif
#if PARAS_DEVICE_NDARRAY_SIM
#include "DevNDArraySim.h"
#endif

#if PARAS_DEVICE_AI_SOFT
#include "DevAiSoft.h"
#endif
#if PARAS_DEVICE_AI_TEST
#include "DevAiTest.h"
#endif
#if PARAS_DEVICE_AO_SOFT || PARAS_DEVICE_BO_SOFT || PARAS_DEVICE_LONGOUT_SOFT || PARAS_DEVICE_STRINGOUT_SOFT || PARAS_DEVICE_WAVEFORM_SOFT || PARAS_DEVICE_AAO_SOFT
#include "DevSoftOutput.h"
#endif
#if PARAS_DEVICE_BI_SOFT
#include "DevBiSoft.h"
#endif
#if PARAS_DEVICE_LONGIN_SOFT
#include "DevLonginSoft.h"
#endif
#if PARAS_DEVICE_STRINGIN_SOFT
#include "DevStringinSoft.h"
#endif
#if PARAS_RECORD_MBBI || PARAS_RECORD_MBBO || PARAS_RECORD_MBBI_DIRECT || PARAS_RECORD_MBBO_DIRECT
#include "MbbRecordSupport.h"
#endif
#if PARAS_RECORD_CALC || PARAS_RECORD_CALCOUT || PARAS_RECORD_FANOUT || PARAS_RECORD_DFANOUT || PARAS_RECORD_SEQ
#include "CalcRecordSupport.h"
#endif
#if PARAS_DEVICE_CALC_SOFT || PARAS_DEVICE_CALCOUT_SOFT || PARAS_DEVICE_FANOUT_SOFT || \
    PARAS_DEVICE_DFANOUT_SOFT || PARAS_DEVICE_SEQ_SOFT
#include "DevSoftScalar.h"
#endif
#if PARAS_DEVICE_AI_RAW_SOFT || PARAS_DEVICE_AO_RAW_SOFT || PARAS_DEVICE_MBBI_SOFT || \
    PARAS_DEVICE_MBBI_RAW_SOFT || PARAS_DEVICE_MBBO_RAW_SOFT || PARAS_DEVICE_MBBI_DIRECT_RAW_SOFT || \
    PARAS_DEVICE_MBBO_DIRECT_RAW_SOFT
#include "DevRawSoft.h"
#endif
#if PARAS_DEVICE_MBBI_DIRECT_SOFT
#include "DevLonginSoft.h"
#endif
#if PARAS_DEVICE_MBBO_SOFT || PARAS_DEVICE_MBBO_DIRECT_SOFT
#include "DevSoftOutput.h"
#endif
#if PARAS_DEVICE_STRUCTURE_SOFT || PARAS_DEVICE_STRUCTURE_ARRAY_SOFT
#include "DevSoftScalar.h"
#endif

#include <cstdio>
#include "../PVA/PVALog.h"

namespace {

bool report(bool ok, const char* kind, const char* name)
{
    if(!ok)
        PVA_LOG(LogLevel::ERROR, "PARAS: failed to register %s '%s'", kind, name);
    return ok;
}

/**
 * @brief Instances have static lifetime: the registries hold non-owning
 *        pointers.
 */
bool registerRecord(const char* recordType, RecordSupport* support)
{
    return report(RecordSupportRegistry::registerSupport(recordType, support),
                  "record support", recordType);
}

/** @brief Register a compiled-in device implementation, and log a failure. */
bool registerDevice(const char* implementationName, DeviceSupport* support)
{
    return report(DeviceImplementationRegistry::registerImplementation(
                      implementationName, support),
                  "device implementation", implementationName);
}

/**
 * @brief What st.cmd's "\<name>_registerRecordDeviceDriver(pdbbase)" does in
 *        PARAS: register the core's record supports and device support
 *        implementations (the EPICS version registers what the .dbd named; here
 *        the core's list is fixed and modules add their own).
 */
bool registerAll()
{
    bool ok = true;

    // ---- Record support: selected by record(type) -------------------------
#if PARAS_RECORD_AI
    static AiRecordSupport aiSupport;
    ok = registerRecord("ai", &aiSupport) && ok;
#endif
#if PARAS_RECORD_AO
    static OutputRecordSupport aoSupport("ao");
    ok = registerRecord("ao", &aoSupport) && ok;
#endif
#if PARAS_RECORD_BI
    static BiRecordSupport biSupport;
    ok = registerRecord("bi", &biSupport) && ok;
#endif
#if PARAS_RECORD_BO
    static BoRecordSupport boSupport;
    ok = registerRecord("bo", &boSupport) && ok;
#endif
#if PARAS_RECORD_LONGIN
    static ScalarRecordSupport longinSupport("longin");
    ok = registerRecord("longin", &longinSupport) && ok;
#endif
#if PARAS_RECORD_LONGOUT
    static OutputRecordSupport longoutSupport("longout");
    ok = registerRecord("longout", &longoutSupport) && ok;
#endif
#if PARAS_RECORD_STRINGIN
    static ScalarRecordSupport stringinSupport("stringin");
    ok = registerRecord("stringin", &stringinSupport) && ok;
#endif
#if PARAS_RECORD_STRINGOUT
    static OutputRecordSupport stringoutSupport("stringout");
    ok = registerRecord("stringout", &stringoutSupport) && ok;
#endif
#if PARAS_RECORD_MBBI
    static MbbiRecordSupport mbbiSupport;
    ok = registerRecord("mbbi", &mbbiSupport) && ok;
#endif
#if PARAS_RECORD_MBBO
    static MbboRecordSupport mbboSupport;
    ok = registerRecord("mbbo", &mbboSupport) && ok;
#endif
#if PARAS_RECORD_MBBI_DIRECT
    static MbbiDirectRecordSupport mbbiDirectSupport;
    ok = registerRecord("mbbiDirect", &mbbiDirectSupport) && ok;
#endif
#if PARAS_RECORD_MBBO_DIRECT
    static MbboDirectRecordSupport mbboDirectSupport;
    ok = registerRecord("mbboDirect", &mbboDirectSupport) && ok;
#endif
#if PARAS_RECORD_CALC
    static CalcRecordSupport calcSupport(false);
    ok = registerRecord("calc", &calcSupport) && ok;
#endif
#if PARAS_RECORD_CALCOUT
    static CalcRecordSupport calcoutSupport(true);
    ok = registerRecord("calcout", &calcoutSupport) && ok;
#endif
#if PARAS_RECORD_FANOUT
    static LinkRecordSupport fanoutSupport("fanout");
    ok = registerRecord("fanout", &fanoutSupport) && ok;
#endif
#if PARAS_RECORD_DFANOUT
    static LinkRecordSupport dfanoutSupport("dfanout");
    ok = registerRecord("dfanout", &dfanoutSupport) && ok;
#endif
#if PARAS_RECORD_SEQ
    static LinkRecordSupport seqSupport("seq");
    ok = registerRecord("seq", &seqSupport) && ok;
#endif
#if PARAS_RECORD_WAVEFORM
    static WaveformRecordSupport waveformSupport;
    ok = registerRecord("waveform", &waveformSupport) && ok;
#endif
#if PARAS_RECORD_AAO
    static WaveformRecordSupport aaoSupport;
    ok = registerRecord("aao", &aaoSupport) && ok;
#endif
#if PARAS_RECORD_STRUCTURE
    static GenericRecordSupport structureSupport("structure");
    ok = registerRecord("structure", &structureSupport) && ok;
#endif
#if PARAS_RECORD_STRUCTURE_ARRAY
    static GenericRecordSupport structureArraySupport("structureArray");
    ok = registerRecord("structureArray", &structureArraySupport) && ok;
#endif

#if PARAS_RECORD_NDARRAY
    static NDArrayRecordSupport ndarraySupport;
    ok = registerRecord("ndarray", &ndarraySupport) && ok;
#endif

    // ---- Device support: published by implementation name -----------------
    // The (record type, DTYP) associations come from the DBD, not from here.
#if PARAS_DEVICE_AI_SOFT
    static DevAiSoft aiSoft;
    ok = registerDevice("devAiSoft", &aiSoft) && ok;
#endif
#if PARAS_DEVICE_AI_TEST
    static DevAiTest aiTest;
    ok = registerDevice("devAiTest", &aiTest) && ok;
#endif
#if PARAS_DEVICE_AO_SOFT
    static DevSoftOutput aoSoft;
    ok = registerDevice("devAoSoft", &aoSoft) && ok;
#endif
#if PARAS_DEVICE_BI_SOFT
    static DevBiSoft biSoft;
    ok = registerDevice("devBiSoft", &biSoft) && ok;
#endif
#if PARAS_DEVICE_BO_SOFT
    static DevSoftOutput boSoft;
    ok = registerDevice("devBoSoft", &boSoft) && ok;
#endif
#if PARAS_DEVICE_LONGIN_SOFT
    static DevLonginSoft longinSoft;
    ok = registerDevice("devLonginSoft", &longinSoft) && ok;
#endif
#if PARAS_DEVICE_LONGOUT_SOFT
    static DevSoftOutput longoutSoft;
    ok = registerDevice("devLongoutSoft", &longoutSoft) && ok;
#endif
#if PARAS_DEVICE_STRINGIN_SOFT
    static DevStringinSoft stringinSoft;
    ok = registerDevice("devStringinSoft", &stringinSoft) && ok;
#endif
#if PARAS_DEVICE_STRINGOUT_SOFT
    static DevSoftOutput stringoutSoft;
    ok = registerDevice("devStringoutSoft", &stringoutSoft) && ok;
#endif
#if PARAS_DEVICE_CALC_SOFT
    static DevSoftScalar calcSoftDevice;
    ok = registerDevice("devCalcSoft", &calcSoftDevice) && ok;
#endif
#if PARAS_DEVICE_CALCOUT_SOFT
    static DevSoftScalar calcoutSoftDevice;
    ok = registerDevice("devCalcoutSoft", &calcoutSoftDevice) && ok;
#endif
#if PARAS_DEVICE_FANOUT_SOFT
    static DevSoftScalar fanoutSoftDevice;
    ok = registerDevice("devFanoutSoft", &fanoutSoftDevice) && ok;
#endif
#if PARAS_DEVICE_DFANOUT_SOFT
    static DevSoftScalar dfanoutSoftDevice;
    ok = registerDevice("devDfanoutSoft", &dfanoutSoftDevice) && ok;
#endif
#if PARAS_DEVICE_SEQ_SOFT
    static DevSoftScalar seqSoftDevice;
    ok = registerDevice("devSeqSoft", &seqSoftDevice) && ok;
#endif
#if PARAS_DEVICE_AI_RAW_SOFT
    static DevInputRawSoft devAiRawSoftInstance;
    ok = registerDevice("devAiRawSoft", &devAiRawSoftInstance) && ok;
#endif
#if PARAS_DEVICE_AO_RAW_SOFT
    static DevOutputRawSoft devAoRawSoftInstance;
    ok = registerDevice("devAoRawSoft", &devAoRawSoftInstance) && ok;
#endif
#if PARAS_DEVICE_MBBI_SOFT
    static DevMbbiSoft devMbbiSoftInstance;
    ok = registerDevice("devMbbiSoft", &devMbbiSoftInstance) && ok;
#endif
#if PARAS_DEVICE_MBBI_RAW_SOFT
    static DevInputRawSoft devMbbiRawSoftInstance;
    ok = registerDevice("devMbbiRawSoft", &devMbbiRawSoftInstance) && ok;
#endif
#if PARAS_DEVICE_MBBO_SOFT
    static DevSoftOutput devMbboSoftInstance;
    ok = registerDevice("devMbboSoft", &devMbboSoftInstance) && ok;
#endif
#if PARAS_DEVICE_MBBO_RAW_SOFT
    static DevOutputRawSoft devMbboRawSoftInstance;
    ok = registerDevice("devMbboRawSoft", &devMbboRawSoftInstance) && ok;
#endif
#if PARAS_DEVICE_MBBI_DIRECT_SOFT
    static DevLonginSoft devMbbiDirectSoftInstance;
    ok = registerDevice("devMbbiDirectSoft", &devMbbiDirectSoftInstance) && ok;
#endif
#if PARAS_DEVICE_MBBI_DIRECT_RAW_SOFT
    static DevInputRawSoft devMbbiDirectRawSoftInstance;
    ok = registerDevice("devMbbiDirectRawSoft", &devMbbiDirectRawSoftInstance) && ok;
#endif
#if PARAS_DEVICE_MBBO_DIRECT_SOFT
    static DevSoftOutput devMbboDirectSoftInstance;
    ok = registerDevice("devMbboDirectSoft", &devMbboDirectSoftInstance) && ok;
#endif
#if PARAS_DEVICE_MBBO_DIRECT_RAW_SOFT
    static DevOutputRawSoft devMbboDirectRawSoftInstance;
    ok = registerDevice("devMbboDirectRawSoft", &devMbboDirectRawSoftInstance) && ok;
#endif
#if PARAS_DEVICE_WAVEFORM_SOFT
    static DevSoftOutput waveformSoft;
    ok = registerDevice("devWaveformSoft", &waveformSoft) && ok;
#endif
#if PARAS_DEVICE_AAO_SOFT
    static DevSoftOutput aaoSoft;
    ok = registerDevice("devAaoSoft", &aaoSoft) && ok;
#endif
#if PARAS_DEVICE_STRUCTURE_SOFT
    static DevSoftScalar structureSoft;
    ok = registerDevice("devStructureSoft", &structureSoft) && ok;
#endif
#if PARAS_DEVICE_STRUCTURE_ARRAY_SOFT
    static DevSoftScalar structureArraySoft;
    ok = registerDevice("devStructureArraySoft", &structureArraySoft) && ok;
#endif

#if PARAS_DEVICE_NDARRAY_SOFT
    static DevNDArraySoft ndarraySoft;
    ok = registerDevice("devNDArraySoft", &ndarraySoft) && ok;
#endif
#if PARAS_DEVICE_NDARRAY_SIM
    static DevNDArraySim ndarraySim;
    ok = registerDevice("devNDArraySim", &ndarraySim) && ok;
#endif
#if PARAS_DEVICE_AI_DRIVER
    static DevDriver devAiDriverInstance(DevDriver::Ai);
    ok = registerDevice("devAiDriver", &devAiDriverInstance) && ok;
#endif
#if PARAS_DEVICE_AO_DRIVER
    static DevDriver devAoDriverInstance(DevDriver::Ao);
    ok = registerDevice("devAoDriver", &devAoDriverInstance) && ok;
#endif
#if PARAS_DEVICE_BI_DRIVER
    static DevDriver devBiDriverInstance(DevDriver::Bi);
    ok = registerDevice("devBiDriver", &devBiDriverInstance) && ok;
#endif
#if PARAS_DEVICE_BO_DRIVER
    static DevDriver devBoDriverInstance(DevDriver::Bo);
    ok = registerDevice("devBoDriver", &devBoDriverInstance) && ok;
#endif
#if PARAS_DEVICE_LONGIN_DRIVER
    static DevDriver devLonginDriverInstance(DevDriver::Longin);
    ok = registerDevice("devLonginDriver", &devLonginDriverInstance) && ok;
#endif
#if PARAS_DEVICE_LONGOUT_DRIVER
    static DevDriver devLongoutDriverInstance(DevDriver::Longout);
    ok = registerDevice("devLongoutDriver", &devLongoutDriverInstance) && ok;
#endif
#if PARAS_DEVICE_MBBI_DRIVER
    static DevDriver devMbbiDriverInstance(DevDriver::Mbbi);
    ok = registerDevice("devMbbiDriver", &devMbbiDriverInstance) && ok;
#endif
#if PARAS_DEVICE_MBBO_DRIVER
    static DevDriver devMbboDriverInstance(DevDriver::Mbbo);
    ok = registerDevice("devMbboDriver", &devMbboDriverInstance) && ok;
#endif
#if PARAS_DEVICE_STRINGIN_DRIVER
    static DevDriver devStringinDriverInstance(DevDriver::Stringin);
    ok = registerDevice("devStringinDriver", &devStringinDriverInstance) && ok;
#endif
#if PARAS_DEVICE_STRINGOUT_DRIVER
    static DevDriver devStringoutDriverInstance(DevDriver::Stringout);
    ok = registerDevice("devStringoutDriver", &devStringoutDriverInstance) && ok;
#endif
#if PARAS_DEVICE_WAVEFORM_DRIVER
    static DevDriver devWaveformDriverInstance(DevDriver::Waveform);
    ok = registerDevice("devWaveformDriver", &devWaveformDriverInstance) && ok;
#endif
#if PARAS_DEVICE_AAO_DRIVER
    static DevDriver devAaoDriverInstance(DevDriver::Aao);
    ok = registerDevice("devAaoDriver", &devAaoDriverInstance) && ok;
#endif
#if PARAS_DEVICE_AI_LLRF
    static DevLLRF devAiLLRFInstance(DevLLRF::Ai);
    ok = registerDevice("devAiLLRF", &devAiLLRFInstance) && ok;
#endif
#if PARAS_DEVICE_AO_LLRF
    static DevLLRF devAoLLRFInstance(DevLLRF::Ao);
    ok = registerDevice("devAoLLRF", &devAoLLRFInstance) && ok;
#endif
#if PARAS_DEVICE_BI_LLRF
    static DevLLRF devBiLLRFInstance(DevLLRF::Bi);
    ok = registerDevice("devBiLLRF", &devBiLLRFInstance) && ok;
#endif
#if PARAS_DEVICE_BO_LLRF
    static DevLLRF devBoLLRFInstance(DevLLRF::Bo);
    ok = registerDevice("devBoLLRF", &devBoLLRFInstance) && ok;
#endif
#if PARAS_DEVICE_LONGIN_LLRF
    static DevLLRF devLonginLLRFInstance(DevLLRF::Longin);
    ok = registerDevice("devLonginLLRF", &devLonginLLRFInstance) && ok;
#endif
#if PARAS_DEVICE_LONGOUT_LLRF
    static DevLLRF devLongoutLLRFInstance(DevLLRF::Longout);
    ok = registerDevice("devLongoutLLRF", &devLongoutLLRFInstance) && ok;
#endif
#if PARAS_DEVICE_WAVEFORM_LLRF
    static DevLLRF devWaveformLLRFInstance(DevLLRF::Waveform);
    ok = registerDevice("devWaveformLLRF", &devWaveformLLRFInstance) && ok;
#endif
#if PARAS_DEVICE_NDARRAY_LLRF
    static DevLLRF devNDArrayLLRFInstance(DevLLRF::NDArray);
    ok = registerDevice("devNDArrayLLRF", &devNDArrayLLRFInstance) && ok;
#endif
#if PARAS_DEVICE_AI_STREAM
    static DevStream devAiStreamInstance(DevStream::Ai);
    ok = registerDevice("devAiStream", &devAiStreamInstance) && ok;
#endif
#if PARAS_DEVICE_AO_STREAM
    static DevStream devAoStreamInstance(DevStream::Ao);
    ok = registerDevice("devAoStream", &devAoStreamInstance) && ok;
#endif
#if PARAS_DEVICE_BI_STREAM
    static DevStream devBiStreamInstance(DevStream::Bi);
    ok = registerDevice("devBiStream", &devBiStreamInstance) && ok;
#endif
#if PARAS_DEVICE_BO_STREAM
    static DevStream devBoStreamInstance(DevStream::Bo);
    ok = registerDevice("devBoStream", &devBoStreamInstance) && ok;
#endif
#if PARAS_DEVICE_LONGIN_STREAM
    static DevStream devLonginStreamInstance(DevStream::Longin);
    ok = registerDevice("devLonginStream", &devLonginStreamInstance) && ok;
#endif
#if PARAS_DEVICE_LONGOUT_STREAM
    static DevStream devLongoutStreamInstance(DevStream::Longout);
    ok = registerDevice("devLongoutStream", &devLongoutStreamInstance) && ok;
#endif
#if PARAS_DEVICE_MBBI_STREAM
    static DevStream devMbbiStreamInstance(DevStream::Mbbi);
    ok = registerDevice("devMbbiStream", &devMbbiStreamInstance) && ok;
#endif
#if PARAS_DEVICE_MBBO_STREAM
    static DevStream devMbboStreamInstance(DevStream::Mbbo);
    ok = registerDevice("devMbboStream", &devMbboStreamInstance) && ok;
#endif
#if PARAS_DEVICE_STRINGIN_STREAM
    static DevStream devStringinStreamInstance(DevStream::Stringin);
    ok = registerDevice("devStringinStream", &devStringinStreamInstance) && ok;
#endif
#if PARAS_DEVICE_STRINGOUT_STREAM
    static DevStream devStringoutStreamInstance(DevStream::Stringout);
    ok = registerDevice("devStringoutStream", &devStringoutStreamInstance) && ok;
#endif
#if PARAS_DEVICE_AI_MODBUS
    static DevModbus devAiModbusInstance(DevModbus::Ai);
    ok = registerDevice("devAiModbus", &devAiModbusInstance) && ok;
#endif
#if PARAS_DEVICE_AO_MODBUS
    static DevModbus devAoModbusInstance(DevModbus::Ao);
    ok = registerDevice("devAoModbus", &devAoModbusInstance) && ok;
#endif
#if PARAS_DEVICE_BI_MODBUS
    static DevModbus devBiModbusInstance(DevModbus::Bi);
    ok = registerDevice("devBiModbus", &devBiModbusInstance) && ok;
#endif
#if PARAS_DEVICE_BO_MODBUS
    static DevModbus devBoModbusInstance(DevModbus::Bo);
    ok = registerDevice("devBoModbus", &devBoModbusInstance) && ok;
#endif
#if PARAS_DEVICE_LONGIN_MODBUS
    static DevModbus devLonginModbusInstance(DevModbus::Longin);
    ok = registerDevice("devLonginModbus", &devLonginModbusInstance) && ok;
#endif
#if PARAS_DEVICE_LONGOUT_MODBUS
    static DevModbus devLongoutModbusInstance(DevModbus::Longout);
    ok = registerDevice("devLongoutModbus", &devLongoutModbusInstance) && ok;
#endif
#if PARAS_DEVICE_MBBI_MODBUS
    static DevModbus devMbbiModbusInstance(DevModbus::Mbbi);
    ok = registerDevice("devMbbiModbus", &devMbbiModbusInstance) && ok;
#endif
#if PARAS_DEVICE_MBBO_MODBUS
    static DevModbus devMbboModbusInstance(DevModbus::Mbbo);
    ok = registerDevice("devMbboModbus", &devMbboModbusInstance) && ok;
#endif
#if PARAS_DEVICE_MBBI_DIRECT_MODBUS
    static DevModbus devMbbiDirectModbusInstance(DevModbus::MbbiDirect);
    ok = registerDevice("devMbbiDirectModbus", &devMbbiDirectModbusInstance) && ok;
#endif
#if PARAS_DEVICE_MBBO_DIRECT_MODBUS
    static DevModbus devMbboDirectModbusInstance(DevModbus::MbboDirect);
    ok = registerDevice("devMbboDirectModbus", &devMbboDirectModbusInstance) && ok;
#endif

    return ok;
}

} // namespace

bool PARAS_registerRecordDeviceDriver()
{
    /* Function-local static: runs registerAll() exactly once. */
    static const bool registered = registerAll();
    return registered;
}
