// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file DevAiSoft.cpp
 * @brief "Soft Channel" for ai: the value comes from INP (a link to another
 *        record, fetched by the IOC before processing) or from a constant.
 *
 * No hardware is involved; useful for calculated and test values.
 */
#include "DevAiSoft.h"
#include "PVRecord.h"

#include <cstdio>
#include <cstdarg>
#include "ConstantLink.h"
#include "../PVA/PVALog.h"



/** @brief Per-record data of Soft Channel ai: the last value read. */
struct DevAiSoftPrivate
{
    double value;

    /** @brief Zero. */
    DevAiSoftPrivate()
        : value(0.0)
    {
    }
};


/** @brief Nothing to set up. */
DevAiSoft::DevAiSoft()
{
}


/**
 * @brief ai Soft Channel: a CONSTANT INP (a number) is the initial source
 *        value; without INP the record keeps its VAL.
 */
long DevAiSoft::initRecord(PVRecord& record,
                           void* data)
{
    DevAiSoftPrivate* privateData =
        static_cast<DevAiSoftPrivate*>(data);

    if(privateData == 0)
    {
        PVA_LOG(LogLevel::ERROR,
            "DevAiSoft::initRecord(%s): "
            "private data is null",
            record.name.c_str());

        return -1;
    }

    PVValue::Node* value =
        record.value.find("value");

    if(value == 0)
    {
        PVA_LOG(LogLevel::ERROR,
            "DevAiSoft::initRecord(%s): "
            "value field not found",
            record.name.c_str());

        return -1;
    }

    if(value->kind != PVValue::Kind::Float64)
    {
        PVA_LOG(LogLevel::ERROR,
            "DevAiSoft::initRecord(%s): "
            "value is not Float64",
            record.name.c_str());

        return -1;
    }

    privateData->value = value->float64Value;

    /* A CONSTANT input link (numeric INP) supplies the initial source value.
     * Without INP the record keeps its VAL, as in earlier PARAS databases. */
    if(!record.deviceInput.empty())
    {
        double parsed = 0.0;
        if(!paras::parseConstantDouble(record.deviceInput, parsed))
        {
            PVA_LOG(LogLevel::ERROR,"DevAiSoft::initRecord(%s): INP '%s' is not a numeric "
                           "constant; only CONSTANT input links are supported "
                           "(PV and hardware links are not implemented)",
                           record.name.c_str(), record.deviceInput.c_str());
            return -1;
        }
        privateData->value = parsed;
        record.value.setFloat64("value", parsed);
    }

    PVA_LOG(LogLevel::DEBUG,
        "DevAiSoft::initRecord(%s): "
        "source value=%f",
        record.name.c_str(),
        privateData->value);

    return 0;
}


/**
 * @brief Give the record the source value (the constant, or the last value
 *        put).
 */
long DevAiSoft::read(PVRecord& record,
                     void* data)
{
    DevAiSoftPrivate* privateData =
        static_cast<DevAiSoftPrivate*>(data);

    if(privateData == 0)
    {
        PVA_LOG(LogLevel::ERROR,
            "DevAiSoft::read(%s): "
            "private data is null",
            record.name.c_str());

        return -1;
    }

    if(!record.value.setFloat64(
           "value",
           privateData->value))
    {
        PVA_LOG(LogLevel::ERROR,
            "DevAiSoft::read(%s): "
            "failed to set value",
            record.name.c_str());

        return -1;
    }

    PVA_LOG(LogLevel::DEBUG,
        "DevAiSoft::read(%s): value=%f",
        record.name.c_str(),
        privateData->value);

    return 0;
}

/** @brief A value put to the record becomes the source value (a double). */
long DevAiSoft::write(PVRecord& record,
                      void* data)
{
    DevAiSoftPrivate* privateData =
        static_cast<DevAiSoftPrivate*>(data);

    if(privateData == 0)
    {
        PVA_LOG(LogLevel::ERROR,
            "DevAiSoft::write(%s): "
            "private data is null",
            record.name.c_str());

        return -1;
    }

    PVValue::Node* value =
        record.value.find("value");

    if(value == 0)
    {
        PVA_LOG(LogLevel::ERROR,
            "DevAiSoft::write(%s): "
            "value field not found",
            record.name.c_str());

        return -1;
    }

    if(value->kind != PVValue::Kind::Float64)
    {
        PVA_LOG(LogLevel::ERROR,
            "DevAiSoft::write(%s): "
            "value is not Float64",
            record.name.c_str());

        return -1;
    }

    privateData->value = value->float64Value;


    PVA_LOG(LogLevel::DEBUG,
        "DevAiSoft::write(%s): value=%f",
        record.name.c_str(),
        privateData->value);

    return 0;
}


void* DevAiSoft::createPrivateData(PVRecord& record)
{
    (void)record;

    DevAiSoftPrivate* privateData =
        new DevAiSoftPrivate();

    return static_cast<void*>(privateData);
}


/** @brief Frees the per-record data made by createPrivateData(). */
void DevAiSoft::destroyPrivateData(void* data)
{
    DevAiSoftPrivate* privateData =
        static_cast<DevAiSoftPrivate*>(data);

    delete privateData;
}
