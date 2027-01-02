// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file NDArrayRecordSupport.cpp
 * @brief The ndarray record: an image (NTNDArray, the areaDetector structure)
 *        as one PV.
 *
 * The device support fills the whole structure (data, dimensions, attributes)
 * when the record processes.
 */
#include "NDArrayRecordSupport.h"
#include "DeviceSupport.h"
#include "PVRecord.h"
#include "NTNDArray.h"

long NDArrayRecordSupport::initRecord(PVRecord& record, int pass)
{
    if(pass == 0 && record.value.find("value") == 0)
        return -1;   // not built as NTNDArray
    return 0;
}

long NDArrayRecordSupport::process(PVRecord& record, DeviceSupport* device, void* privateData)
{
    if(device == 0)
        return -1;
    const long status = device->read(record, privateData);
    if(status != 0)
        return status;
    if(record.maxArrayElements != 0 && ntndarray::elementCount(record.value) > record.maxArrayElements)
        return -1;
    return 0;
}

long NDArrayRecordSupport::write(PVRecord& record, DeviceSupport* device, void* privateData)
{
    if(record.maxArrayElements != 0 && ntndarray::elementCount(record.value) > record.maxArrayElements)
        return -1;
    return device != 0 ? device->write(record, privateData) : -1;
}
