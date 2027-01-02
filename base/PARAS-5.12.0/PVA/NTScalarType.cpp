// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file NTScalarType.cpp
 * @brief The NTScalar layout (epics:nt/NTScalar:1.0): value, alarm, timeStamp,
 *        display (limits, units, precision, form), control (drive limits) and
 *        valueAlarm (HIHI ... with severities), the structure pvget shows for
 *        an ai or ao.
 */
#include "NTScalarType.h"

/**
 * @brief The NTScalar type, with the optional parts (display, form, control,
 *        valueAlarm) as asked.
 */
TypeDef NTScalarType::build(
    bool display,
    bool form,
    bool control,
    bool valueAlarm)
{
    TypeDef def(
        PVATypeCode::Struct,
        "epics:nt/NTScalar:1.0");

    TypeDef::Field* root = def.root();

    // -------------------------------------------------
    // value
    // -------------------------------------------------
    def.addField(
        root,
        PVATypeCode::Float64,
        "value");

    // -------------------------------------------------
    // alarm
    // Field name  = "alarm"
    // Structure ID = "alarm_t"
    // -------------------------------------------------
    TypeDef::Field* alarm =
        def.addStruct(
            root,
            "alarm",
            "alarm_t");

    def.addField(
        alarm,
        PVATypeCode::Int32,
        "severity");

    def.addField(
        alarm,
        PVATypeCode::Int32,
        "status");

    def.addField(
        alarm,
        PVATypeCode::String,
        "message");

    // -------------------------------------------------
    // timeStamp
    // Field name  = "timeStamp"
    // Structure ID = "time_t"
    // -------------------------------------------------
    TypeDef::Field* timeStamp =
        def.addStruct(
            root,
            "timeStamp",
            "time_t");

    def.addField(
        timeStamp,
        PVATypeCode::Int64,
        "secondsPastEpoch");

    def.addField(
        timeStamp,
        PVATypeCode::Int32,
        "nanoseconds");

    def.addField(
        timeStamp,
        PVATypeCode::Int32,
        "userTag");

    // -------------------------------------------------
    // display
    // Anonymous structure
    // -------------------------------------------------
    if(display)
    {
        TypeDef::Field* displayField =
            def.addStruct(
                root,
                "display");

        def.addField(
            displayField,
            PVATypeCode::Float64,
            "limitLow");

        def.addField(
            displayField,
            PVATypeCode::Float64,
            "limitHigh");

        def.addField(
            displayField,
            PVATypeCode::String,
            "description");

        def.addField(
            displayField,
            PVATypeCode::String,
            "units");

        // ---------------------------------------------
        // form
        // Anonymous structure
        // ---------------------------------------------
        if(form)
        {
            def.addField(
                displayField,
                PVATypeCode::Int32,
                "precision");

            TypeDef::Field* formField =
                def.addStruct(
                    displayField,
                    "form", "enum_t");

            def.addField(
                formField,
                PVATypeCode::Int32,
                "index");

            def.addField(
                formField,
                PVATypeCode::StringArray,
                "choices");
        }
    }

    // -------------------------------------------------
    // control
    // Anonymous structure
    // -------------------------------------------------
    if(control)
    {
        TypeDef::Field* controlField =
            def.addStruct(
                root,
                "control");

        def.addField(
            controlField,
            PVATypeCode::Float64,
            "limitLow");

        def.addField(
            controlField,
            PVATypeCode::Float64,
            "limitHigh");

        def.addField(
            controlField,
            PVATypeCode::Float64,
            "minStep");
    }

    // -------------------------------------------------
    // valueAlarm
    // Anonymous structure
    // -------------------------------------------------
    if(valueAlarm)
    {
        TypeDef::Field* alarmField =
            def.addStruct(
                root,
                "valueAlarm");

        def.addField(
            alarmField,
            PVATypeCode::Bool,
            "active");

        def.addField(
            alarmField,
            PVATypeCode::Float64,
            "lowAlarmLimit");

        def.addField(
            alarmField,
            PVATypeCode::Float64,
            "lowWarningLimit");

        def.addField(
            alarmField,
            PVATypeCode::Float64,
            "highWarningLimit");

        def.addField(
            alarmField,
            PVATypeCode::Float64,
            "highAlarmLimit");

        def.addField(
            alarmField,
            PVATypeCode::Int32,
            "lowAlarmSeverity");

        def.addField(
            alarmField,
            PVATypeCode::Int32,
            "lowWarningSeverity");

        def.addField(
            alarmField,
            PVATypeCode::Int32,
            "highWarningSeverity");

        def.addField(
            alarmField,
            PVATypeCode::Int32,
            "highAlarmSeverity");

        def.addField(
            alarmField,
            PVATypeCode::Float64,
            "hysteresis");
    }

    // -------------------------------------------------
    // Assign sequential offsets and parent distances
    // -------------------------------------------------
    def.assignOffsets();

    return def;
}
