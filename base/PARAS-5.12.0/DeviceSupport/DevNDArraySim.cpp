// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file DevNDArraySim.cpp
 * @brief "Sim" images for the ndarray record: each processing makes a test
 *        image (a moving pattern) so image clients can be tried without a
 *        camera.
 */
#include "DevNDArraySim.h"
#include "OSALTime.h"
#include "PVRecord.h"
#include "NTNDArray.h"

#include <cstring>
#include <vector>

namespace {

/**
 * @brief Per-record data of the ndarray simulator: element type, dimensions,
 *        frame counter and the frame buffer.
 */
struct SimState
{
    uint8_t elementCode;
    std::vector<int32_t> dims;
    int32_t frame;
    std::vector<uint8_t> buffer;
    /**
     * @brief The 256 levels encoded as the element type, repeated to cover one
     *        row plus a full period: element k holds level k & 0xFF.
     *
     * Any row of the pattern is then one memcpy from offset (row start level).
     */
    std::vector<uint8_t> strip;
    /** @brief Unsigned bytes, frame 0. */
    SimState() : elementCode(0x24), frame(0) {}
};

/**
 * @brief Store v little-endian in `width` bytes: NTNDArray data is a byte
 *        array.
 */
void putLE(uint8_t* p, uint64_t v, unsigned width)
{
    for(unsigned i = 0; i < width; ++i)
        p[i] = static_cast<uint8_t>(v >> (8 * i));
}

/**
 * @brief level 0..255 encoded as the element type (integers scaled to their
 *        range).
 */
void encode(uint8_t* p, uint8_t code, unsigned level)
{
    const unsigned width = pvDataElementWidth(code);
    if((code & 0xE0) == 0x40)
    {
        if(width == 4) { float f = level / 255.0f; uint32_t r; std::memcpy(&r, &f, 4); putLE(p, r, 4); }
        else           { double d = level / 255.0; uint64_t r; std::memcpy(&r, &d, 8); putLE(p, r, 8); }
        return;
    }
    if((code & 0xE0) == 0x00) { p[0] = level >= 128 ? 1 : 0; return; }   // boolean
    /* Scale 0..255 to the type's full positive range. */
    const bool isUnsigned = (code & 0x04) != 0;
    const unsigned bits = 8 * width - (isUnsigned ? 0 : 1);
    const uint64_t scaled = bits >= 64 ? static_cast<uint64_t>(level) << 56
                          : static_cast<uint64_t>(level) * ((1ull << bits) - 1) / 255u;
    putLE(p, scaled, width);
}

} // namespace

void* DevNDArraySim::createPrivateData(PVRecord&)
{
    return new SimState();
}

/** @brief Frees the per-record data made by createPrivateData(). */
void DevNDArraySim::destroyPrivateData(void* data)
{
    delete static_cast<SimState*>(data);
}

/** @brief Needs DIMS (the image size); pre-encodes a strip of pixel values. */
long DevNDArraySim::initRecord(PVRecord& record, void* privateData)
{
    SimState* state = static_cast<SimState*>(privateData);
    const PVValue::Node* u = record.value.find("value");
    if(state == 0 || u == 0 || u->unionSelector.empty())
        return -1;
    for(unsigned code = 0; code < 0x100; ++code)
    {
        const char* member = ntndarray::unionMember(static_cast<uint8_t>(code));
        if(member != 0 && u->unionSelector == member) { state->elementCode = static_cast<uint8_t>(code); break; }
    }
    const PVValue::Node* d = record.value.find("dimension");
    for(std::size_t i = 0; d != 0 && i < d->structureArrayValue.size(); ++i)
        state->dims.push_back(d->structureArrayValue[i].children.at("size").int32Value);
    return state->dims.empty() ? -1 : 0;   // the simulation needs DIMS
}

/**
 * @brief A new frame: a gradient moving 4 levels per frame (element (x, y) has
 *        level (x + y + 4 * frame) & 0xFF).
 *
 * Each row is copied from the pre-encoded strip, which makes a 640x480 image
 * about 8 times faster.
 */
long DevNDArraySim::read(PVRecord& record, void* privateData)
{
    SimState* s = static_cast<SimState*>(privateData);
    const std::size_t width = static_cast<std::size_t>(s->dims[0]);
    std::size_t count = 1;
    for(std::size_t i = 0; i < s->dims.size(); ++i)
        count *= static_cast<std::size_t>(s->dims[i]);
    const unsigned bytes = pvDataElementWidth(s->elementCode);
    s->buffer.resize(count * bytes);
    ++s->frame;

    /* Pattern: element (x, y) has level (x + y + 4 * frame) & 0xFF, a
     * gradient moving 4 levels per frame. Each row is the previous row
     * shifted by one level, so every row is a copy out of the pre-encoded
     * strip instead of encoding each element. For a 640x480 USHORT image
     * this cuts record processing from about 2 ms to 0.25 ms, which matters
     * because SCAN runs it whether or not anybody is subscribed. */
    if(s->strip.empty())
    {
        const std::size_t stripElements = width + 256u;
        s->strip.resize(stripElements * bytes);
        for(std::size_t k = 0; k < stripElements; ++k)
            encode(&s->strip[k * bytes], s->elementCode, static_cast<unsigned>(k & 0xFFu));
    }
    const std::size_t rowBytes = width * bytes;
    const std::size_t rows = width == 0 ? 0 : count / width;
    const unsigned frameLevel = 4u * static_cast<unsigned>(s->frame);
    for(std::size_t y = 0; y < rows; ++y)
    {
        const std::size_t start = (y + frameLevel) & 0xFFu;
        std::memcpy(&s->buffer[y * rowBytes], &s->strip[start * bytes], rowBytes);
    }

    /* Acquisition time from the OSAL clock (std::chrono::system_clock has
     * no meaningful wall clock on FreeRTOS). 0 if no time is available. */
    pva::osal::TimeStamp now;
    if(!pva::osal::getCurrentTime(now))
        now = pva::osal::TimeStamp();
    ntndarray::Frame f;
    f.elementCode = s->elementCode;
    f.data = s->buffer.data();
    f.bytes = s->buffer.size();
    f.dims = s->dims;
    f.uniqueId = s->frame;
    f.secondsPastEpoch = now.secondsPastEpoch;
    f.nanoseconds = now.nanoseconds;
    ntndarray::Attribute a;
    a.name = "SimFrame"; a.descriptor = "Simulation frame counter"; a.sourceType = 0;
    a.value.kind = PVValue::Kind::Int32; a.value.int32Value = s->frame;
    f.attributes.push_back(a);
    return ntndarray::setFrame(record.value, f) ? 0 : -1;
}
