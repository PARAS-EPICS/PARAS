// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file CalcRecordSupport.cpp
 * @brief Record support for calc and calcout: compile CALC (and OCAL) once at
 *        init with CalcEngine, then each process evaluates it on A..L (the
 *        steps are listed above CalcRecordSupport::process below).
 */
#include "CalcRecordSupport.h"

#include "CalcEngine.h"
#include "PVRecord.h"
#include "RecordFields.h"
#include "AlarmStatus.h"
#include "ValueAlarmSupport.h"
#include "../PVA/PVALog.h"

#include <cmath>
#include <string>

namespace {


/** @brief The record's current value as a double. */
double currentValue(const PVRecord& record)
{
    const PVValue::Node* n = record.value.find("value");
    if(n == nullptr) return 0.0;
    if(n->kind == PVValue::Kind::Float64) return n->float64Value;
    if(n->kind == PVValue::Kind::Int32) return n->int32Value;
    return 0.0;
}

/** @brief Read the inputs A..L from the record's fields. */
void loadArgs(const PVRecord& record, double* args)
{
    for(int k = 0; k < 12; ++k)
        args[k] = paras::fieldNumber(record, std::string(1, static_cast<char>('A' + k)), 0.0);
}

/** @brief Write the inputs A..L back (an expression may assign them). */
void storeArgs(PVRecord& record, const double* args)
{
    /* Assignments (A:=...) change the inputs, as in EPICS. */
    for(int k = 0; k < 12; ++k)
    {
        const std::string name(1, static_cast<char>('A' + k));
        if(paras::fieldNumber(record, name, 0.0) != args[k] || paras::hasField(record, name))
            paras::setFieldNumber(record, name, args[k]);
    }
}

/**
 * @brief Compile expression field `field` (CALC or OCAL) into `e`.
 *
 * @return false with an error logged when it is not valid
 */
bool compileField(const PVRecord& record, const char* field, paras::CalcExpression& e)
{
    std::string error;
    if(!e.compile(paras::fieldText(record, field), error))
    {
        PVA_LOG(LogLevel::ERROR, "Record %s: illegal %s '%s': %s", record.name.c_str(), field,
                paras::fieldText(record, field).c_str(), error.c_str());
        return false;
    }
    return true;
}

/** @brief Raise INVALID/CALC (the expression failed). */
void setCalcAlarm(PVRecord& record)
{
    record.value.setInt32("alarm.severity", 3);
    record.value.setInt32("alarm.status", paras::pvaAlarmStatus("CALC"));
    record.value.setString("alarm.message", "CALC");
}

/** @brief menuCalcoutOOPT / menuCalcoutDOPT text or index. */
int menuIndex(const PVRecord& record, const char* field, const char* const* names, int n)
{
    const std::string t = paras::fieldText(record, field);
    for(int k = 0; k < n; ++k)
        if(t == names[k])
            return k;
    char* end = 0;
    const long v = std::strtol(t.c_str(), &end, 10);
    return (end != t.c_str() && *end == '\0' && v >= 0 && v < n) ? static_cast<int>(v) : 0;
}

} // namespace

long CalcRecordSupport::initRecord(PVRecord& record, int pass)
{
    if(pass != 0)
        return 0;
    if(record.value.find("value") == nullptr)
        return -1;
    paras::CalcExpression e;
    if(!compileField(record, "CALC", e))
        return -1;
    if(output_ && paras::hasField(record, "OCAL") && !compileField(record, "OCAL", e))
        return -1;
    return 0;
}

/**
 * @brief calc and calcout. The IOC has already copied the input links INPA..INPL
 * into the fields A..L. Then:
 *   1. compile CALC (here at every processing; a bad CALC gives a CALC
 *      alarm) and evaluate it with A..L and the old VAL
 *   2. store the result in VAL and apply the limit alarms
 *   3. calcout only: decide from OOPT whether to write OUT ("On Change",
 *      "When Non-zero" ...), and what (DOPT: the result, or OCAL); PVAL
 *      remembers the previous result for the "change" and "transition"
 *      options. The IOC writes OUT after processing when __OUT is "1".
 */
long CalcRecordSupport::process(PVRecord& record, DeviceSupport*, void*)
{
    paras::CalcExpression calc;
    std::string error;
    if(!calc.compile(paras::fieldText(record, "CALC"), error))
    {
        setCalcAlarm(record);
        return 0;
    }
    double args[12];
    loadArgs(record, args);
    const double previous = currentValue(record);
    const double value = calc.evaluate(args, previous);
    storeArgs(record, args);
    record.value.setFloat64("value", value);
    paras::evaluateValueAlarm(record);

    if(!output_)
        return 0;

    /* calcout: whether OUT is written, and with what. */
    static const char* const oopt[] = { "Every Time", "On Change", "When Zero", "When Non-zero",
                                        "Transition To Zero", "Transition To Non-zero" };
    static const char* const dopt[] = { "Use CALC", "Use OCAL" };
    const double pval = paras::fieldNumber(record, "PVAL", previous);
    bool fire = false;
    switch(menuIndex(record, "OOPT", oopt, 6))
    {
    case 0: fire = true; break;
    case 1: fire = value != pval; break;
    case 2: fire = value == 0.0; break;
    case 3: fire = value != 0.0; break;
    case 4: fire = pval != 0.0 && value == 0.0; break;
    case 5: fire = pval == 0.0 && value != 0.0; break;
    }
    double oval = value;
    if(menuIndex(record, "DOPT", dopt, 2) == 1)
    {
        paras::CalcExpression ocal;
        if(!ocal.compile(paras::fieldText(record, "OCAL"), error))
        {
            setCalcAlarm(record);
            return 0;
        }
        loadArgs(record, args);
        oval = ocal.evaluate(args, value);
        storeArgs(record, args);
    }
    paras::setFieldNumber(record, "PVAL", value);
    paras::setFieldNumber(record, "OVAL", oval);
    paras::setFieldText(record, "__OUT", fire ? "1" : "0");   // read by the IOC
    return 0;
}

/**
 * @brief fanout, dfanout and seq: their work is all links (the IOC follows them
 *        after processing); dfanout also applies limit alarms to VAL.
 */
long LinkRecordSupport::initRecord(PVRecord& record, int pass)
{
    if(pass == 0 && record.value.find("value") == nullptr)
        return -1;
    return 0;
}

long LinkRecordSupport::process(PVRecord& record, DeviceSupport*, void*)
{
    /* dfanout: value alarms on VAL, as EPICS dfanout does. */
    if(type_ == "dfanout")
        paras::evaluateValueAlarm(record);
    return 0;
}
