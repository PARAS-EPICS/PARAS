// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file BpmRecordSupport.cpp
 * @brief Record support for the bpm record type: how one processing turns four
 *        button amplitudes into a beam position, with its alarms.
 *
 * The class is described in BpmRecordSupport.h; this file is the
 * implementation.
 *
 * Two places hold a record's data, and this file writes both:
 *   - record fields (KX, X, SUM ...): what the .db sets and what links, CA and
 *     dbpr see; read with paras::fieldNumber(), written with setFieldNumber()
 *   - record.value: the pvAccess structure clients get (value, alarm,
 *     timeStamp, bpm.x ...); written with record.value.setFloat64() etc.
 */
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

/**
 * @brief Helpers used only in this file (an unnamed namespace keeps them
 *        private to it, like "static" functions in C).
 */
namespace
{

/* "NO_ALARM" "MINOR" "MAJOR" "INVALID" (or 0..3) -> 0..3. */
/**
 * @brief A severity field (NBSV, PLSV) may be written as text, as in a .db
 *        (field(NBSV, "MAJOR")), or as a number.
 *
 * EPICS severities are 0 NO_ALARM, 1 MINOR, 2 MAJOR, 3 INVALID.
 */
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

/**
 * @brief Reads an int32 from the pvAccess value tree by its dotted path
 *        ("alarm.severity"); 0 if the path does not exist or has another type.
 */
int32_t int32At(const PVRecord& record, const char* path)
{
    const PVValue::Node* n = record.value.find(path);
    return n && n->kind == PVValue::Kind::Int32 ? n->int32Value : 0;
}

/**
 * @brief The pvAccess alarm structure has three fields: severity (0..3, as
 *        above), status (a pvAccess code: 0 NONE, 1 DEVICE, 2 DRIVER, 3 RECORD
 *        ...) and a message.
 *
 * Channel Access shows the message's first word as STAT.
 */
void setAlarm(PVRecord& record, int severity, const std::string& message)
{
    record.value.setInt32("alarm.severity", severity);
    record.value.setInt32("alarm.status", severity ? 3 : 0);   // 3: RECORD
    record.value.setString("alarm.message", severity ? message : std::string("NO_ALARM"));
}

/* The extra structure, added to the ai layout before its offsets are fixed. */
/**
 * @brief A record's pvAccess structure is described by a TypeDef (field names
 *        and types). createAnalogScalar() builds the usual NTScalar layout of
 *        an ai (value, alarm, timeStamp, display, control, valueAlarm) and
 *        calls this hook so we can add our own sub-structure before the layout
 *        is fixed.
 *
 * Clients then see e.g. "bpm.x" next to "value".
 */
void addBpmFields(TypeDef& type, TypeDef::Field* root)
{
    TypeDef::Field* bpm = type.addStruct(root, "bpm", "");
    const char* const names[] = { "a", "b", "c", "d", "x", "y", "sum", "q" };
    for(int k = 0; k < 8; ++k)
        type.addField(bpm, PVATypeCode::Float64, names[k]);
    type.addField(bpm, PVATypeCode::Bool, "valid");
}

/**
 * @brief Our own alarm is remembered in field BALM so it can be cleared when
 *        the condition goes away (the limit check leaves the alarm alone when
 *        no limits are set, so a stale "no beam" would otherwise stay).
 */
const char* const OWN_ALARM = "BALM";

} // namespace

/**
 * @brief createRecord() runs once per bpm record while the database is loaded
 *        (dbLoadRecords), before iocInit. def is the record as the .db wrote
 *        it: its name, type and fields.
 *
 * Returning false stops the load with an error.
 */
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
    // Start every result at 0 and "not valid", so a client that connects
    // before the first processing reads defined numbers.
    for(int k = 0; k < 8; ++k)
        record.value.setFloat64(names[k], 0.0);
    record.value.setBool("bpm.valid", false);
    return true;
}

/**
 * @brief initRecord() is called at iocInit.
 *
 * Everything here needs only the record itself, so it runs in pass 0; pass 1 is
 * for work that needs other records to be initialised first (links). A non-zero
 * return stops the IOC: bad settings are found at start-up, not at the first
 * beam.
 */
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

/**
 * @brief process() runs with the record locked, so nothing else changes the
 *        record while we compute.
 *
 * The IOC does the rest after we return: time stamp (unless the device support
 * gives one), monitors to clients (only fields that changed), and the forward
 * link (FLNK).
 */
long BpmRecordSupport::process(PVRecord& record, DeviceSupport* deviceSupport, void* devicePrivate)
{
    // A bpm without DTYP has nothing to read the buttons from.
    if(deviceSupport == 0)
        return -1;

    /* 1. The device fills A, B, C, D (and may set timeStamp). */
    const long status = deviceSupport->read(record, devicePrivate);
    if(status != 0)
        // Non-zero from read(): no new data (for example no trigger yet). Returning
        // it leaves the record as it was and, if it was never processed, undefined
        // (UDF INVALID), as EPICS does.
        return status;

    const double a = paras::fieldNumber(record, "A");
    const double b = paras::fieldNumber(record, "B");
    const double c = paras::fieldNumber(record, "C");
    const double d = paras::fieldNumber(record, "D");
    const double sum = a + b + c + d;

    /* 2. Position by difference over sum, unless there is no beam. */
    // With too little signal the difference over sum is mostly noise, so the
    // position from such a pulse would be meaningless.
    const double smin = paras::fieldNumber(record, "SMIN", 0.0);
    const bool valid = sum > 0.0 && sum >= smin;
    double x = paras::fieldNumber(record, "X");
    double y = paras::fieldNumber(record, "Y");
    double q = paras::fieldNumber(record, "Q");
    // Difference over sum: a beam closer to the right-hand buttons (A, D)
    // gives them more signal, so (A + D) - (B + C) is positive. Dividing by the
    // sum makes the result independent of the beam intensity. KX converts the
    // ratio to millimetres; XOFF corrects for a BPM not mounted on axis.
    if(valid)
    {
        x = paras::fieldNumber(record, "KX", 10.0) * ((a + d) - (b + c)) / sum
          - paras::fieldNumber(record, "XOFF", 0.0);
        y = paras::fieldNumber(record, "KY", 10.0) * ((a + b) - (c + d)) / sum
          - paras::fieldNumber(record, "YOFF", 0.0);
        q = ((a + c) - (b + d)) / sum;
    }

    // Publish the results twice: as record fields (for links and CA) and in
    // the pvAccess structure (for PVA clients).
    paras::setFieldNumber(record, "X", x);
    paras::setFieldNumber(record, "Y", y);
    paras::setFieldNumber(record, "SUM", sum);
    paras::setFieldNumber(record, "Q", q);
    paras::setFieldNumber(record, "VALID", valid ? 1 : 0);

    // "value" is the main value of the PV, what a client reads with
    // pvget LINAC:BPM01 or caget LINAC:BPM01 (VAL).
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
    // evaluateValueAlarm() applies the ai alarm fields (HIHI, HIGH, LOW, LOLO
    // with their severities and HYST) to "value". It sets or clears only those
    // limit alarms, so an alarm we raised ourselves last time must be cleared
    // first, or it could stay after its cause went away.
    if(paras::fieldNumber(record, OWN_ALARM) != 0)
        setAlarm(record, 0, std::string());
    paras::evaluateValueAlarm(record);

    // Our two conditions: no beam (NBSV) and beam outside the orbit window
    // (PLSV). As in EPICS, the most severe alarm wins: ours replaces a limit
    // alarm only if it is more severe.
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

/**
 * @brief A measured position cannot be set by a client: refuse every put to
 *        VAL.
 *
 * Fields used as settings (KX, XLIM ...) are still writable through CA, for
 * example caput LINAC:BPM01.XLIM 3.
 */
long BpmRecordSupport::write(PVRecord& record, DeviceSupport* deviceSupport, void* devicePrivate)
{
    (void)record;
    (void)deviceSupport;
    (void)devicePrivate;
    return -1;
}
