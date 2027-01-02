// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file avginRecord.cpp
 * @brief Record type "avgin": an analog input that averages its last NAVG
 *        readings.
 *
 * Implements avginRecord.h.
 */
#include "avginRecord.h"

#include "DeviceSupport.h"
#include "PVRecord.h"
#include "PVRecordFactory.h"
#include "ValueAlarmSupport.h"
#include "PVALog.h"

#include <algorithm>
#include <cstdlib>
#include <vector>

namespace {

/**
 * @brief The avg structure, added to the ai layout before its offsets are
 *        fixed.
 */
void addAvgFields(TypeDef& type, TypeDef::Field* root)
{
    TypeDef::Field* avg = type.addStruct(root, "avg", "");
    type.addField(avg, PVATypeCode::Int32, "size");
    type.addField(avg, PVATypeCode::Int32, "n");
    type.addField(avg, PVATypeCode::DoubleArray, "window");
    type.addField(avg, PVATypeCode::Float64, "last");
    type.addField(avg, PVATypeCode::Float64, "min");
    type.addField(avg, PVATypeCode::Float64, "max");
}

} // namespace

/**
 * @brief Runs while dbLoadRecords reads the .db.
 *
 * The ai layout plus our "avg" structure; NAVG comes from the record's fields
 * in the .db.
 */
bool AvginRecordSupport::createRecord(const DBRecordDef& def, PVRecord& record)
{
    if(!PVRecordFactory::createAnalogScalar(def, record, &addAvgFields))
        return false;
    int size = std::atoi(PVRecordFactory::field(def, "NAVG", "10").c_str());
    if(size < 1 || size > 10000)
    {
        PVA_LOG(LogLevel::ERROR, "%s: NAVG must be 1..10000", def.name.c_str());
        return false;
    }
    record.value.setInt32("avg.size", size);
    record.value.setInt32("avg.n", 0);
    record.value.setDoubleArray("avg.window", std::vector<double>());   // an array exists once set
    return true;
}

long AvginRecordSupport::initRecord(PVRecord& record, int pass)
{
    if(pass == 0 && (record.value.find("avg.size") == nullptr || record.value.find("avg.window") == nullptr))
    {
        PVA_LOG(LogLevel::ERROR, "%s: avgin record without avg.size", record.name.c_str());
        return -1;
    }
    return 0;
}

/**
 * @brief One processing = one new reading.
 *
 * The window is a moving average: the newest reading is added, the oldest
 * dropped once there are NAVG.
 */
long AvginRecordSupport::process(PVRecord& record, DeviceSupport* device, void* devicePrivate)
{
    if(device == nullptr)
        return -1;
    /* 1. The device support puts one reading in value. */
    const long status = device->read(record, devicePrivate);
    if(status != 0)
        return status;
    const PVValue::Node* value = record.value.find("value");
    const PVValue::Node* sizeNode = record.value.find("avg.size");
    const PVValue::Node* windowNode = record.value.find("avg.window");
    if(value == nullptr || sizeNode == nullptr || windowNode == nullptr)
        return -1;
    const double reading = value->float64Value;

    /* 2. Slide the window and compute the statistics. */
    const int size = sizeNode->int32Value;
    std::vector<double> window = windowNode->doubleArrayValue;
    window.push_back(reading);
    if(static_cast<int>(window.size()) > size)
        window.erase(window.begin(), window.end() - size);
    double sum = 0;
    for(double v : window)
        sum += v;
    record.value.setDoubleArray("avg.window", window);
    record.value.setInt32("avg.n", static_cast<int32_t>(window.size()));
    record.value.setFloat64("avg.last", reading);
    record.value.setFloat64("avg.min", *std::min_element(window.begin(), window.end()));
    record.value.setFloat64("avg.max", *std::max_element(window.begin(), window.end()));
    record.value.setFloat64("value", sum / window.size());

    /* 3. Limit alarms on the mean, as an ai does. */
    // The limit alarms of an ai (HIHI ... LOLO with their severities and HYST),
    // applied to the mean.
    paras::evaluateValueAlarm(record);
    return 0;
}

long AvginRecordSupport::write(PVRecord&, DeviceSupport*, void*)
{
    return -1;                                   // an input: clients cannot write it
}
