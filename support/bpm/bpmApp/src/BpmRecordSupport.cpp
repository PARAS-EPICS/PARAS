// SPDX-License-Identifier: LicenseRef-PARAS
#include "BpmRecordSupport.h"

#include "DeviceSupport.h"
#include "PVRecord.h"
#include "PVRecordFactory.h"
#include "RecordFields.h"
#include "ValueAlarmSupport.h"
#include "PVALog.h"

#include <cmath>
#include <cstdio>
#include <string>

namespace
{

/* "NO_ALARM" "MINOR" "MAJOR" "INVALID" (or 0..3) -> 0..3. */
int severityField(const PVRecord& record, const char* name, int fallback)
{
    const std::string s = paras::fieldText(record, name);
    if(s.empty()) return fallback;
    if(s == "NO_ALARM") return 0;
    if(s == "MINOR")    return 1;
    if(s == "MAJOR")    return 2;
    if(s == "INVALID")  return 3;
    const double n = paras::fieldNumber(record, name, fallback);
    return (n >= 0 && n <= 3) ? static_cast<int>(n) : fallback;
}

int32_t int32At(const PVRecord& record, const char* path)
{
    const PVValue::Node* n = record.value.find(path);
    return n && n->kind == PVValue::Kind::Int32 ? n->int32Value : 0;
}

void setAlarm(PVRecord& record, int severity, const std::string& message)
{
    record.value.setInt32("alarm.severity", severity);
    record.value.setInt32("alarm.status", severity ? 3 : 0);   // 3: RECORD
    record.value.setString("alarm.message", severity ? message : std::string("NO_ALARM"));
}

/* The extra structure, added to the ai layout before its offsets are fixed. */
void addBpmFields(TypeDef& type, TypeDef::Field* root)
{
    TypeDef::Field* bpm = type.addStruct(root, "bpm", "");
    const char* const names[] = { "a", "b", "c", "d", "x", "y", "sum", "q" };
    for(int k = 0; k < 8; ++k)
        type.addField(bpm, PVATypeCode::Float64, names[k]);
    type.addField(bpm, PVATypeCode::Bool, "valid");
}

/* Our own alarm is remembered in field BALM so it can be cleared when the
 * condition goes away (the limit check leaves the alarm alone when no limits
 * are set, so a stale "no beam" would otherwise stay). */
const char* const OWN_ALARM = "BALM";

} // namespace

bool BpmRecordSupport::createRecord(const DBRecordDef& def, PVRecord& record)
{
    /* EGU defaults to mm: a position. */
    DBRecordDef withUnits = def;
    if(withUnits.fields.find("EGU") == withUnits.fields.end())
        withUnits.fields["EGU"] = "mm";
    if(!PVRecordFactory::createAnalogScalar(withUnits, record, &addBpmFields))
        return false;
    const char* const names[] = { "bpm.a", "bpm.b", "bpm.c", "bpm.d",
                                  "bpm.x", "bpm.y", "bpm.sum", "bpm.q" };
    for(int k = 0; k < 8; ++k)
        record.value.setFloat64(names[k], 0.0);
    record.value.setBool("bpm.valid", false);
    return true;
}

long BpmRecordSupport::initRecord(PVRecord& record, int pass)
{
    if(pass != 0)
        return 0;
    if(record.value.find("bpm.sum") == 0)
    {
        PVA_LOG(LogLevel::ERROR, "%s: bpm record without the bpm structure", record.name.c_str());
        return -1;
    }
    const double kx = paras::fieldNumber(record, "KX", 10.0);
    const double ky = paras::fieldNumber(record, "KY", 10.0);
    if(!(kx > 0.0) || !(ky > 0.0))
    {
        PVA_LOG(LogLevel::ERROR, "%s: KX and KY must be > 0 (KX=%g KY=%g)",
                record.name.c_str(), kx, ky);
        return -1;
    }
    paras::setFieldNumber(record, OWN_ALARM, 0);
    paras::setFieldNumber(record, "VALID", 0);
    return 0;
}

long BpmRecordSupport::process(PVRecord& record, DeviceSupport* deviceSupport, void* devicePrivate)
{
    if(deviceSupport == 0)
        return -1;

    /* 1. The device fills A, B, C, D (and may set timeStamp). */
    const long status = deviceSupport->read(record, devicePrivate);
    if(status != 0)
        return status;

    const double a = paras::fieldNumber(record, "A");
    const double b = paras::fieldNumber(record, "B");
    const double c = paras::fieldNumber(record, "C");
    const double d = paras::fieldNumber(record, "D");
    const double sum = a + b + c + d;

    /* 2. Position by difference over sum, unless there is no beam. */
    const double smin = paras::fieldNumber(record, "SMIN", 0.0);
    const bool valid = sum > 0.0 && sum >= smin;
    double x = paras::fieldNumber(record, "X");
    double y = paras::fieldNumber(record, "Y");
    double q = paras::fieldNumber(record, "Q");
    if(valid)
    {
        x = paras::fieldNumber(record, "KX", 10.0) * ((a + d) - (b + c)) / sum
          - paras::fieldNumber(record, "XOFF", 0.0);
        y = paras::fieldNumber(record, "KY", 10.0) * ((a + b) - (c + d)) / sum
          - paras::fieldNumber(record, "YOFF", 0.0);
        q = ((a + c) - (b + d)) / sum;
    }

    paras::setFieldNumber(record, "X", x);
    paras::setFieldNumber(record, "Y", y);
    paras::setFieldNumber(record, "SUM", sum);
    paras::setFieldNumber(record, "Q", q);
    paras::setFieldNumber(record, "VALID", valid ? 1 : 0);

    record.value.setFloat64("value", x);
    record.value.setFloat64("bpm.a", a);
    record.value.setFloat64("bpm.b", b);
    record.value.setFloat64("bpm.c", c);
    record.value.setFloat64("bpm.d", d);
    record.value.setFloat64("bpm.x", x);
    record.value.setFloat64("bpm.y", y);
    record.value.setFloat64("bpm.sum", sum);
    record.value.setFloat64("bpm.q", q);
    record.value.setBool("bpm.valid", valid);

    /* 3. Alarms. Drop our own alarm from the last update, run the ai limit
     *    check on X, then raise ours if it is more severe. */
    if(paras::fieldNumber(record, OWN_ALARM) != 0)
        setAlarm(record, 0, std::string());
    paras::evaluateValueAlarm(record);

    int ownSeverity = 0;
    char text[96] = "";
    const double xlim = paras::fieldNumber(record, "XLIM", 0.0);
    const double ylim = paras::fieldNumber(record, "YLIM", 0.0);
    if(!valid)
    {
        ownSeverity = severityField(record, "NBSV", 2);
        std::snprintf(text, sizeof text, "SOFT: no beam (SUM %.4g < SMIN %.4g)", sum, smin);
    }
    else if((xlim > 0.0 && std::fabs(x) > xlim) || (ylim > 0.0 && std::fabs(y) > ylim))
    {
        ownSeverity = severityField(record, "PLSV", 1);
        std::snprintf(text, sizeof text, "HIGH: outside orbit window (X %.3f, Y %.3f)", x, y);
    }
    const bool ours = ownSeverity > int32At(record, "alarm.severity");
    if(ours)
        setAlarm(record, ownSeverity, text);
    paras::setFieldNumber(record, OWN_ALARM, ours ? 1 : 0);
    return 0;
}

long BpmRecordSupport::write(PVRecord& record, DeviceSupport* deviceSupport, void* devicePrivate)
{
    (void)record;
    (void)deviceSupport;
    (void)devicePrivate;
    return -1;
}
