// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file WaveformRecordSupport.cpp
 * @brief The waveform record: the device reads an array of FTVL (DOUBLE, LONG,
 *        STRING ...), at most NELM elements; NORD is the number it actually
 *        holds.
 */
#include "WaveformRecordSupport.h"
#include "DeviceSupport.h"
#include "PVRecord.h"
long WaveformRecordSupport::initRecord(PVRecord& record, int pass)
{
    if(pass == 0) {
        const PVValue::Node* value = record.value.find("value");
        if(!value || (value->kind != PVValue::Kind::DoubleArray && value->kind != PVValue::Kind::StringArray))
            return -1;
        if(record.maxArrayElements && value->kind == PVValue::Kind::DoubleArray &&
           value->doubleArrayValue.size() > record.maxArrayElements) return -1;
        if(record.maxArrayElements && value->kind == PVValue::Kind::StringArray &&
           value->stringArrayValue.size() > record.maxArrayElements) return -1;
    }
    return 0;
}
namespace {

/**
 * @brief An input waveform: its device support reads (INP), as an EPICS
 *        waveform.
 */
bool isInput(const DeviceSupport* device)
{
    return device != 0 && device->acceptsInputLink() && !device->acceptsOutputLink();
}

} // namespace

/**
 * @brief Input waveform (device support with an INP link, e.g. DTYP "LLRF"):
 *        the device fills VAL, at most NELM elements (more are cut off, as
 *        EPICS waveform record support does with NORD <= NELM).
 *
 * It may complete asynchronously (kDevicePending). Output waveforms do their
 * I/O in write().
 */
long WaveformRecordSupport::process(PVRecord& record, DeviceSupport* device, void* data)
{
    if(!isInput(device))
        return 0;
    const long status = device->read(record, data);
    if(status == kDevicePending || status < 0)
        return status;
    PVValue::Node* value = record.value.find("value");
    if(value != 0 && record.maxArrayElements != 0)
    {
        if(value->kind == PVValue::Kind::DoubleArray && value->doubleArrayValue.size() > record.maxArrayElements)
            value->doubleArrayValue.resize(record.maxArrayElements);
        else if(value->kind == PVValue::Kind::StringArray && value->stringArrayValue.size() > record.maxArrayElements)
            value->stringArrayValue.resize(record.maxArrayElements);
    }
    return status;
}
long WaveformRecordSupport::write(PVRecord& record, DeviceSupport* device, void* data)
{
    const PVValue::Node* value = record.value.find("value");
    if(!value) return -1;
    size_t count = 0;
    if(value->kind == PVValue::Kind::DoubleArray) count = value->doubleArrayValue.size();
    else if(value->kind == PVValue::Kind::StringArray) count = value->stringArrayValue.size();
    else return -1;
    if(record.maxArrayElements && count > record.maxArrayElements) return -1;
    if(isInput(device))
        return 0;   // a put to an input waveform just sets VAL, until the next read
    return device ? device->write(record, data) : -1;
}
