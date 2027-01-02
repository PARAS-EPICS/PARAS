// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file DevIrqKernel.cpp
 * @brief Device support "Kernel IRQ" (tutorial): reads the parasirq kernel
 *        module.
 *
 * Implements DevIrqKernel.h.
 */
#include "DevIrqKernel.h"

#include "IoScan.h"
#include "PVRecord.h"
#include "PVALog.h"
#include "../kernel/parasirq.h"

#include <atomic>
#include <cerrno>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>

#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <unistd.h>

namespace
{

/* Per-record state: the open device, its reader thread and the latest sample. */
/**
 * @brief std::thread, std::mutex and std::atomic: this device support talks to
 *        a Linux kernel module, so it is Linux-only and may use the C++
 *        standard library's threads directly instead of the OSAL.
 */
struct IrqChannel
{
    /** @brief A channel for record `recordName` (device not opened yet). */
    explicit IrqChannel(const std::string& recordName)
        : fd(-1), scanList(recordName), stop(false), haveSample(false)
    {
        std::memset(&latest, 0, sizeof(latest));
    }

    std::string path;
    int fd;
    paras::IoScanList scanList;   ///< one interrupt source -> one scan list
    std::thread reader;
    std::atomic<bool> stop;

    std::mutex lock;              ///< protects latest / haveSample
    parasirq_sample latest;
    bool haveSample;
};

/**
 * @brief INP "@/dev/parasirq" -> "/dev/parasirq"; empty -> the default device.
 */
std::string devicePath(const std::string& inp)
{
    std::string path = inp;
    const std::string::size_type first = path.find_first_not_of(" \t@");
    path = first == std::string::npos ? std::string() : path.substr(first);
    const std::string::size_type last = path.find_last_not_of(" \t");
    path = last == std::string::npos ? std::string() : path.substr(0, last + 1);
    return path.empty() ? std::string(PARASIRQ_DEVICE) : path;
}

/**
 * @brief Reader thread: wait for an interrupt, fetch its sample, ask the IOC to
 *        process the record. poll() times out every 200 ms only so that stop is
 *        noticed at shutdown; it does not poll the device.
 */
void readerLoop(IrqChannel* ch)
{
    while(!ch->stop.load())
    {
        pollfd p;
        p.fd = ch->fd;
        p.events = POLLIN;
        p.revents = 0;
        const int ready = ::poll(&p, 1, 200);
        if(ready < 0)
        {
            if(errno == EINTR)
                continue;
            PVA_LOG(LogLevel::ERROR, "Kernel IRQ %s: poll failed: %s",
                    ch->path.c_str(), std::strerror(errno));
            return;
        }
        if(ready == 0)
            continue;
        if(!(p.revents & POLLIN))
        {
            /* No data, only an error or hang-up (e.g. a test FIFO with no
             * writer yet): back off instead of spinning. */
            ::usleep(100000);
            continue;
        }

        /* Take every sample waiting; the record gets the newest one. If
         * several interrupts arrived before the IOC processed the record,
         * the sequence number jumps and the record support counts them as
         * missed. */
        bool got = false;
        parasirq_sample sample;
        for(;;)
        {
            const ssize_t n = ::read(ch->fd, &sample, sizeof(sample));
            if(n == static_cast<ssize_t>(sizeof(sample)))
            {
                std::lock_guard<std::mutex> guard(ch->lock);
                ch->latest = sample;
                ch->haveSample = true;
                got = true;
                continue;
            }
            if(n > 0)
                PVA_LOG(LogLevel::WARN, "Kernel IRQ %s: short read of %d bytes ignored",
                        ch->path.c_str(), static_cast<int>(n));
            break;   // EAGAIN: nothing more to read
        }
        if(got)
            paras::scanIoRequest(&ch->scanList);
    }
}

} // namespace

void* DevIrqKernel::createPrivateData(PVRecord& record)
{
    return new IrqChannel(record.name);
}

void DevIrqKernel::destroyPrivateData(void* data)
{
    IrqChannel* ch = static_cast<IrqChannel*>(data);
    if(ch == 0)
        return;
    ch->stop.store(true);
    if(ch->reader.joinable())
        ch->reader.join();
    if(ch->fd >= 0)
        ::close(ch->fd);
    delete ch;
}

long DevIrqKernel::initRecord(PVRecord& record, void* privateData)
{
    IrqChannel* ch = static_cast<IrqChannel*>(privateData);
    if(ch == 0)
        return -1;

    ch->path = devicePath(record.deviceInput);
    ch->fd = ::open(ch->path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if(ch->fd < 0)
    {
        PVA_LOG(LogLevel::ERROR, "%s: cannot open %s: %s (is the parasirq module loaded?)",
                record.name.c_str(), ch->path.c_str(), std::strerror(errno));
        return -1;
    }

    ch->reader = std::thread(readerLoop, ch);
    pthread_setname_np(ch->reader.native_handle(), "PARASIrqRead");
    PVA_LOG(LogLevel::INFO, "%s: reading interrupts from %s",
            record.name.c_str(), ch->path.c_str());
    return 0;
}

long DevIrqKernel::getIoIntInfo(int cmd, PVRecord& record, void* privateData,
                                paras::IoScanList*& list)
{
    (void)cmd;
    (void)record;
    IrqChannel* ch = static_cast<IrqChannel*>(privateData);
    list = ch ? &ch->scanList : 0;
    return ch ? 0 : -1;
}

long DevIrqKernel::read(PVRecord& record, void* privateData)
{
    IrqChannel* ch = static_cast<IrqChannel*>(privateData);
    if(ch == 0)
        return -1;

    parasirq_sample sample;
    {
        std::lock_guard<std::mutex> guard(ch->lock);
        if(!ch->haveSample)
            return -1;   // no interrupt yet: the record stays undefined
        sample = ch->latest;
    }

    record.value.setFloat64("value", static_cast<double>(sample.value));
    record.value.setInt64("irq.count", static_cast<int64_t>(sample.seq));
    record.value.setInt64("timeStamp.secondsPastEpoch",
                          static_cast<int64_t>(sample.timestamp_ns / 1000000000ULL));
    record.value.setInt32("timeStamp.nanoseconds",
                          static_cast<int32_t>(sample.timestamp_ns % 1000000000ULL));
    return 0;
}
