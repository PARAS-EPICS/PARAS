// SPDX-License-Identifier: LicenseRef-PARAS
#include "DevNDArraySoft.h"
#include "PVRecord.h"
#include "NTNDArray.h"

long DevNDArraySoft::write(PVRecord& record, void*)
{
    const PVValue::Node* codec = record.value.find("codec.name");
    const bool compressed = codec != 0 && !codec->stringValue.empty();
    const std::size_t count = ntndarray::elementCount(record.value);

    if(!compressed && ntndarray::dimensionProduct(record.value) != count)
        return -1;   // dimensions do not describe the data

    const PVValue::Node* u = record.value.find("value");
    std::size_t bytes = 0;
    if(u != 0 && !u->unionSelector.empty())
    {
        std::map<std::string, PVValue::Node>::const_iterator m = u->children.find(u->unionSelector);
        if(m != u->children.end())
            bytes = m->second.kind == PVValue::Kind::RawArray ? m->second.rawBytes.size()
                                                              : m->second.doubleArrayValue.size() * 8;
    }
    if(!compressed)
    {
        record.value.setInt64("uncompressedSize", static_cast<int64_t>(bytes));
        record.value.setInt64("compressedSize", static_cast<int64_t>(bytes));
    }
    else
        record.value.setInt64("compressedSize", static_cast<int64_t>(bytes));
    return 0;
}
