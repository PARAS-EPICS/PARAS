// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file PVValueConverterTest.cpp
 * @brief PVValueConverterTest - NTScalar -> PVValue conversion.
 *
 * Checks that every NTScalar member lands in the right PVValue field with the
 * right kind and value, that a second conversion overwrites the first, and
 * that fields outside the NTScalar layout are left alone.
 *
 * The converter's "if(!set...) return false" exits are defensive: the paths it
 * writes are fixed, contain no "[index]" part, and PVValue::findOrCreate only
 * fails for an empty path segment or an index into a non-array node. They
 * cannot be reached through the public API and are recorded as such in the
 * coverage plan (docs/COVERAGE_PLAN.md) rather than tested.
 */
#include "PVA/PVValueConverter.h"
#include "PVA/NTScalar.h"
#include "PVA/PVValue.h"

#include <cstdio>
#include <string>
#include <vector>

static int failures = 0;
#define CHECK(cond)                                                          \
    do { if(!(cond)) { ++failures;                                           \
        std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while(0)

/** @brief An NTScalar with every field set from `base`. */
static NTScalar sample(double base)
{
    NTScalar s;
    s.value = base + 0.5;
    s.alarmSeverity = 2;
    s.alarmStatus = 3;
    s.alarmMessage = "HIHI";
    s.secondsPastEpoch = 1793114310LL;
    s.nanoseconds = 957455730;
    s.userTag = 7;
    s.displayLimitLow = -10.0;
    s.displayLimitHigh = 10.0;
    s.displayDescription = "Analog input";
    s.displayUnits = "mA";
    s.displayPrecision = 3;
    s.formIndex = 1;
    s.formChoices = std::vector<std::string>{"Default", "String", "Binary"};
    s.controlLimitLow = -5.0;
    s.controlLimitHigh = 5.0;
    s.controlMinStep = 0.25;
    s.valueAlarmActive = true;
    s.lowAlarmLimit = 0.0;
    s.lowWarningLimit = 2.0;
    s.highWarningLimit = 8.0;
    s.highAlarmLimit = base;
    s.lowAlarmSeverity = 2;
    s.lowWarningSeverity = 1;
    s.highWarningSeverity = 1;
    s.highAlarmSeverity = 2;
    s.hysteresis = 0.2;
    return s;
}

/** @brief True when the double at `path` is `expect`. */
static bool f64(const PVValue& v, const char* path, double expect)
{
    const PVValue::Node* n = v.find(path);
    return n && n->kind == PVValue::Kind::Float64 && n->float64Value == expect;
}
/** @brief True when the int32 at `path` is `expect`. */
static bool i32(const PVValue& v, const char* path, int32_t expect)
{
    const PVValue::Node* n = v.find(path);
    return n && n->kind == PVValue::Kind::Int32 && n->int32Value == expect;
}
/** @brief True when the int64 at `path` is `expect`. */
static bool i64(const PVValue& v, const char* path, int64_t expect)
{
    const PVValue::Node* n = v.find(path);
    return n && n->kind == PVValue::Kind::Int64 && n->int64Value == expect;
}
/** @brief True when the string at `path` is `expect`. */
static bool str(const PVValue& v, const char* path, const std::string& expect)
{
    const PVValue::Node* n = v.find(path);
    return n && n->kind == PVValue::Kind::String && n->stringValue == expect;
}

/** @brief Check every field of `v` against `s`. */
static void checkAll(const PVValue& v, const NTScalar& s)
{
    CHECK(f64(v, "value", s.value));
    CHECK(i32(v, "alarm.severity", s.alarmSeverity));
    CHECK(i32(v, "alarm.status", s.alarmStatus));
    CHECK(str(v, "alarm.message", s.alarmMessage));
    CHECK(i64(v, "timeStamp.secondsPastEpoch", s.secondsPastEpoch));
    CHECK(i32(v, "timeStamp.nanoseconds", s.nanoseconds));
    CHECK(i32(v, "timeStamp.userTag", s.userTag));
    CHECK(f64(v, "display.limitLow", s.displayLimitLow));
    CHECK(f64(v, "display.limitHigh", s.displayLimitHigh));
    CHECK(str(v, "display.description", s.displayDescription));
    CHECK(str(v, "display.units", s.displayUnits));
    CHECK(i32(v, "display.precision", s.displayPrecision));
    CHECK(i32(v, "display.form.index", s.formIndex));
    const PVValue::Node* choices = v.find("display.form.choices");
    CHECK(choices && choices->kind == PVValue::Kind::StringArray &&
          choices->stringArrayValue == s.formChoices);
    CHECK(f64(v, "control.limitLow", s.controlLimitLow));
    CHECK(f64(v, "control.limitHigh", s.controlLimitHigh));
    CHECK(f64(v, "control.minStep", s.controlMinStep));
    const PVValue::Node* active = v.find("valueAlarm.active");
    CHECK(active && active->kind == PVValue::Kind::Bool &&
          active->boolValue == s.valueAlarmActive);
    CHECK(f64(v, "valueAlarm.lowAlarmLimit", s.lowAlarmLimit));
    CHECK(f64(v, "valueAlarm.lowWarningLimit", s.lowWarningLimit));
    CHECK(f64(v, "valueAlarm.highWarningLimit", s.highWarningLimit));
    CHECK(f64(v, "valueAlarm.highAlarmLimit", s.highAlarmLimit));
    CHECK(i32(v, "valueAlarm.lowAlarmSeverity", s.lowAlarmSeverity));
    CHECK(i32(v, "valueAlarm.lowWarningSeverity", s.lowWarningSeverity));
    CHECK(i32(v, "valueAlarm.highWarningSeverity", s.highWarningSeverity));
    CHECK(i32(v, "valueAlarm.highAlarmSeverity", s.highAlarmSeverity));
    CHECK(f64(v, "valueAlarm.hysteresis", s.hysteresis));
}

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    /* 1. Conversion into an empty value creates every field. */
    PVValue value;
    NTScalar first = sample(10.0);
    CHECK(PVValueConverter::fromNTScalar(first, value));
    checkAll(value, first);

    /* 2. A second conversion overwrites every field, including the bool
     *    (true -> false) and the choices array (shrinks to one entry). */
    NTScalar second = sample(20.0);
    second.valueAlarmActive = false;
    second.alarmMessage = "";
    second.formChoices = std::vector<std::string>{"Only"};
    CHECK(PVValueConverter::fromNTScalar(second, value));
    checkAll(value, second);

    /* 3. Fields outside the NTScalar layout are not touched. */
    PVValue extra;
    CHECK(extra.setString("record.name", "TEST:AI"));
    CHECK(PVValueConverter::fromNTScalar(first, extra));
    CHECK(str(extra, "record.name", "TEST:AI"));
    checkAll(extra, first);

    if(failures)
    {
        std::printf("PVValueConverterTest: FAIL (%d)\n", failures);
        return 1;
    }
    std::puts("PVValueConverterTest: PASS");
    return 0;
}
