// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file DevDmaKernel.cpp
 * @brief Device support "Kernel DMA" for ndarray (CAM) records (tutorial, part
 *        2).
 *
 * Implements DevDmaKernel.h.
 */
#include "DevDmaKernel.h"

#include "DmaSource.h"
#include "IoScan.h"
#include "NTNDArray.h"
#include "PVRecord.h"
#include "PVALog.h"

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <pthread.h>

namespace
{

const uint8_t UINT8_CODE = 0x24;    ///< pvData element code of ubyte (FTVL UCHAR)
const uint8_t UINT16_CODE = 0x25;   ///< pvData element code of ushort (FTVL USHORT)

/**
 * @brief Per-record data: the frame source, the I/O Intr list, the reader
 *        thread and the frame waiting for the record.
 */
struct DmaChannel
{
    /** @brief A channel for record `recordName` (not started). */
    explicit DmaChannel(const std::string& recordName)
        : scanList(recordName), stop(false), havePending(false),
          skipped(0), integrityErrors(0) {}

    std::unique_ptr<DmaSource> source;
    paras::IoScanList scanList;
    std::thread reader;
    std::atomic<bool> stop;

    std::mutex lock;              ///< protects pending / havePending / skipped
    parasdma_frame pending;       ///< newest completed frame, slot owned by us
    bool havePending;
    uint64_t skipped;
    uint64_t integrityErrors;     ///< used only from read(), under the record lock
};

/** @brief Reader thread: one descriptor per DMA-complete interrupt. */
void readerLoop(DmaChannel* ch)
{
    while(!ch->stop.load())
    {
        parasdma_frame frame;
        const int got = ch->source->waitFrame(frame, 200);
        if(got < 0)
        {
            PVA_LOG(LogLevel::ERROR, "Kernel DMA %s: reading frames failed", ch->scanList.name().c_str());
            return;
        }
        if(got == 0)
            continue;
        {
            std::lock_guard<std::mutex> guard(ch->lock);
            if(ch->havePending)
            {
                /* The IOC has not processed the previous frame yet: keep the
                 * newest, give the older slot straight back to the DMA engine. */
                ch->source->release(ch->pending.slot);
                ++ch->skipped;
            }
            ch->pending = frame;
            ch->havePending = true;
        }
        paras::scanIoRequest(&ch->scanList);
    }
}

/**
 * @brief The frame goes into an NTNDArray (the areaDetector image structure);
 *        attributes carry extra facts per frame (number, overruns) that image
 *        viewers show next to the picture.
 */
ntndarray::Attribute attribute(const char* name, const char* descriptor, int64_t value)
{
    ntndarray::Attribute a;
    a.name = name;
    a.descriptor = descriptor;
    a.sourceType = 0;   // driver
    a.value.kind = PVValue::Kind::Int64;
    a.value.int64Value = value;
    return a;
}

} // namespace

void* DevDmaKernel::createPrivateData(PVRecord& record)
{
    return new DmaChannel(record.name);
}

void DevDmaKernel::destroyPrivateData(void* data)
{
    DmaChannel* ch = static_cast<DmaChannel*>(data);
    if(ch == 0)
        return;
    ch->stop.store(true);
    if(ch->reader.joinable())
        ch->reader.join();
    delete ch;   // closes the device and unmaps the ring
}

long DevDmaKernel::initRecord(PVRecord& record, void* privateData)
{
    DmaChannel* ch = static_cast<DmaChannel*>(privateData);
    if(ch == 0)
        return -1;

    ch->source.reset(DmaSource::create(record.deviceInput));
    std::string error;
    if(!ch->source->open(error))
    {
        PVA_LOG(LogLevel::ERROR, "%s: %s", record.name.c_str(), error.c_str());
        return -1;
    }
    const parasdma_info& info = ch->source->info();

    /* The record's pixel type must match the ring: USHORT for 16-bit
     * frames, UCHAR for 8-bit frames (module option bpp=1). */
    const bool eightBit = info.bytes_per_pixel == 1;
    const PVValue::Node* u = record.value.find("value");
    if(u == 0 || u->unionSelector != ntndarray::unionMember(eightBit ? UINT8_CODE : UINT16_CODE))
    {
        PVA_LOG(LogLevel::ERROR, "%s: the DMA ring has %u-bit pixels, so FTVL must be \"%s\"",
                record.name.c_str(), info.bytes_per_pixel * 8, eightBit ? "UCHAR" : "USHORT");
        return -1;
    }

    std::vector<int32_t> dims;
    const PVValue::Node* d = record.value.find("dimension");
    for(size_t i = 0; d != 0 && i < d->structureArrayValue.size(); ++i)
        dims.push_back(d->structureArrayValue[i].children.at("size").int32Value);
    if(dims.size() != 2 || dims[0] != static_cast<int32_t>(info.width) ||
       dims[1] != static_cast<int32_t>(info.height))
    {
        PVA_LOG(LogLevel::ERROR, "%s: DIMS must be \"%u %u\" to match the DMA ring",
                record.name.c_str(), info.width, info.height);
        return -1;
    }

    ch->reader = std::thread(readerLoop, ch);
    pthread_setname_np(ch->reader.native_handle(), "PARASDmaRead");
    PVA_LOG(LogLevel::INFO, "%s: DMA ring %ux%u x %u bit, %u slots", record.name.c_str(),
            info.width, info.height, info.bytes_per_pixel * 8, info.nslots);
    return 0;
}

long DevDmaKernel::getIoIntInfo(int cmd, PVRecord& record, void* privateData,
                                paras::IoScanList*& list)
{
    (void)cmd;
    (void)record;
    DmaChannel* ch = static_cast<DmaChannel*>(privateData);
    list = ch ? &ch->scanList : 0;
    return ch ? 0 : -1;
}

long DevDmaKernel::read(PVRecord& record, void* privateData)
{
    DmaChannel* ch = static_cast<DmaChannel*>(privateData);
    if(ch == 0 || !ch->source)
        return -1;

    parasdma_frame frame;
    uint64_t skipped;
    {
        std::lock_guard<std::mutex> guard(ch->lock);
        if(!ch->havePending)
            return -1;   // no new frame since the last processing
        frame = ch->pending;
        ch->havePending = false;
        skipped = ch->skipped;
    }

    /* The slot is ours until we release it, so the image can be read
     * straight from the mapped DMA buffer. */
    const parasdma_info& info = ch->source->info();
    const uint8_t* bytes = ch->source->slotData(frame.slot);
    const size_t count = static_cast<size_t>(info.width) * info.height;
    const bool eightBit = info.bytes_per_pixel == 1;

    /* Integrity: the image must belong to this descriptor and be complete:
     * the frame number tagged into the first pixels, and the last pixel. */
    uint32_t tagged;
    bool lastOk;
    if(eightBit)
    {
        tagged = static_cast<uint32_t>(bytes[0]) | (static_cast<uint32_t>(bytes[1]) << 8) |
                 (static_cast<uint32_t>(bytes[2]) << 16) | (static_cast<uint32_t>(bytes[3]) << 24);
        lastOk = bytes[count - 1] == parasdma_pixel8(info.width - 1, info.height - 1, frame.frame);
    }
    else
    {
        const uint16_t* pixels = reinterpret_cast<const uint16_t*>(bytes);
        tagged = static_cast<uint32_t>(pixels[0]) | (static_cast<uint32_t>(pixels[1]) << 16);
        lastOk = pixels[count - 1] == parasdma_pixel(info.width - 1, info.height - 1, frame.frame);
    }
    if(tagged != static_cast<uint32_t>(frame.frame) || !lastOk)
        ++ch->integrityErrors;

    ntndarray::Frame f;
    f.elementCode = eightBit ? UINT8_CODE : UINT16_CODE;
    f.data = bytes;
    f.bytes = frame.bytes;
    f.dims.push_back(static_cast<int32_t>(info.width));
    f.dims.push_back(static_cast<int32_t>(info.height));
    f.uniqueId = static_cast<int32_t>(frame.frame);
    f.secondsPastEpoch = static_cast<int64_t>(frame.timestamp_ns / 1000000000ULL);
    f.nanoseconds = static_cast<int32_t>(frame.timestamp_ns % 1000000000ULL);
    f.attributes.push_back(attribute("DmaFrame", "DMA frame number", static_cast<int64_t>(frame.frame)));
    f.attributes.push_back(attribute("Overruns", "Frames lost in the kernel: ring full",
                                     static_cast<int64_t>(frame.overruns)));
    f.attributes.push_back(attribute("Skipped", "Frames superseded before processing",
                                     static_cast<int64_t>(skipped)));
    f.attributes.push_back(attribute("IntegrityErrors", "Images not matching their descriptor",
                                     static_cast<int64_t>(ch->integrityErrors)));
    f.attributes.push_back(attribute("Slot", "DMA slot of this frame", frame.slot));

    const bool ok = ntndarray::setFrame(record.value, f);   // the one copy
    ch->source->release(frame.slot);
    return ok ? 0 : -1;
}
