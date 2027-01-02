// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file DmaSource.cpp
 * @brief What the "Kernel DMA" device support needs from a DMA ring (tutorial).
 *
 * Implements DmaSource.h.
 */
#include "DmaSource.h"

#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

namespace
{

/* ---- /dev/parasdma --------------------------------------------------------- */
/**
 * @brief Frames from /dev/parasdma: wait for a descriptor, look at the slot
 *        through the mmap'ed ring, release it when the record has copied it.
 */
class KernelDmaSource : public DmaSource
{
public:
    /** @brief A source on the device at `path` (not opened). */
    explicit KernelDmaSource(const std::string& path)
        : path_(path), fd_(-1), map_(MAP_FAILED), mapBytes_(0)
    {
        std::memset(&info_, 0, sizeof(info_));
    }
    /** @brief Unmaps the ring and closes the device. */
    ~KernelDmaSource()
    {
        if(map_ != MAP_FAILED)
            ::munmap(map_, mapBytes_);
        if(fd_ >= 0)
            ::close(fd_);
    }

    bool open(std::string& error)
    {
        fd_ = ::open(path_.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if(fd_ < 0)
        {
            error = "cannot open " + path_ + ": " + std::strerror(errno) +
                    (errno == EBUSY ? " (another process has it open)"
                                    : " (is the parasdma module loaded?)");
            return false;
        }
        if(::ioctl(fd_, PARASDMA_GET_INFO, &info_) != 0)
        {
            error = "PARASDMA_GET_INFO failed: " + std::string(std::strerror(errno));
            return false;
        }
        mapBytes_ = static_cast<size_t>(info_.nslots) * info_.slot_size;
        map_ = ::mmap(0, mapBytes_, PROT_READ, MAP_SHARED, fd_, 0);
        if(map_ == MAP_FAILED)
        {
            error = "mmap of the DMA ring failed: " + std::string(std::strerror(errno));
            return false;
        }
        return true;
    }

    /** @brief The ring's geometry. */
    const parasdma_info& info() const { return info_; }

    int waitFrame(parasdma_frame& frame, int timeoutMs)
    {
        pollfd p;
        p.fd = fd_;
        p.events = POLLIN;
        p.revents = 0;
        const int ready = ::poll(&p, 1, timeoutMs);
        if(ready < 0)
            return errno == EINTR ? 0 : -1;
        if(ready == 0 || !(p.revents & POLLIN))
            return 0;
        const ssize_t n = ::read(fd_, &frame, sizeof(frame));
        if(n == static_cast<ssize_t>(sizeof(frame)))
            return 1;
        return (n < 0 && errno == EAGAIN) ? 0 : -1;
    }

    const uint8_t* slotData(uint32_t slot) const
    {
        return static_cast<const uint8_t*>(map_) + static_cast<size_t>(slot) * info_.slot_size;
    }

    void release(uint32_t slot)
    {
        ::ioctl(fd_, PARASDMA_RELEASE, &slot);
    }

private:
    std::string path_;
    int fd_;
    void* map_;
    size_t mapBytes_;
    parasdma_info info_;
};

/* ---- In-process ring with the module's rules ------------------------------- */
/**
 * @brief The same rules in the process itself, for PCs without the kernel
 *        module (make test): the record and device support code cannot tell the
 *        difference.
 */
class SimDmaSource : public DmaSource
{
public:
    /**
     * @brief A simulated source: a frame every `periodMs` (default 100) with
     *        `bits` per pixel.
     */
    SimDmaSource(unsigned periodMs, unsigned bits)
        : periodMs_(periodMs ? periodMs : 100), stop_(false), frame_(0), overruns_(0), next_(0)
    {
        info_.width = 640;
        info_.height = 480;
        info_.bytes_per_pixel = bits == 8 ? 1 : 2;
        info_.nslots = 8;
        info_.slot_size = static_cast<uint64_t>(info_.width) * info_.height * info_.bytes_per_pixel;
    }
    /** @brief Stops the frame thread. */
    ~SimDmaSource()
    {
        stop_ = true;
        if(engine_.joinable())
            engine_.join();
    }

    bool open(std::string&)
    {
        ring_.assign(static_cast<size_t>(info_.nslots) * info_.slot_size, 0);
        state_.assign(info_.nslots, Free);
        engine_ = std::thread(&SimDmaSource::run, this);
        return true;
    }

    /** @brief The ring's geometry. */
    const parasdma_info& info() const { return info_; }

    int waitFrame(parasdma_frame& frame, int timeoutMs)
    {
        std::unique_lock<std::mutex> lock(mutex_);
        if(!ready_.wait_for(lock, std::chrono::milliseconds(timeoutMs),
                            [this] { return !queue_.empty(); }))
            return 0;
        frame = queue_.front();
        queue_.pop_front();
        state_[frame.slot] = User;
        return 1;
    }

    const uint8_t* slotData(uint32_t slot) const
    {
        return &ring_[static_cast<size_t>(slot) * info_.slot_size];
    }

    void release(uint32_t slot)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if(slot < state_.size() && state_[slot] == User)
            state_[slot] = Free;
    }

private:
    /** @brief The state of a simulated slot (as in the kernel module). */
    enum State { Free, Filling, Queued, User };

    /**
     * @brief The frame thread: fill a free slot with the test pattern every
     *        period, or count an overrun.
     */
    void run()
    {
        std::chrono::steady_clock::time_point due = std::chrono::steady_clock::now();
        while(!stop_)
        {
            due += std::chrono::milliseconds(periodMs_);
            std::this_thread::sleep_until(due);

            uint32_t slot = info_.nslots;
            uint64_t frame;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                frame = ++frame_;
                for(uint32_t i = 0; i < info_.nslots; ++i)
                {
                    const uint32_t s = (next_ + i) % info_.nslots;
                    if(state_[s] == Free) { slot = s; break; }
                }
                if(slot == info_.nslots) { ++overruns_; continue; }   // ring full
                state_[slot] = Filling;
                next_ = (slot + 1) % info_.nslots;
            }

            uint8_t* b = &ring_[static_cast<size_t>(slot) * info_.slot_size];
            if(info_.bytes_per_pixel == 1)
            {
                for(uint32_t y = 0; y < info_.height; ++y)
                    for(uint32_t x = 0; x < info_.width; ++x)
                        b[y * info_.width + x] = parasdma_pixel8(x, y, frame);
                for(int i = 0; i < 4; ++i)
                    b[i] = static_cast<uint8_t>((frame >> (8 * i)) & 0xFF);
            }
            else
            {
                uint16_t* p = reinterpret_cast<uint16_t*>(b);
                for(uint32_t y = 0; y < info_.height; ++y)
                    for(uint32_t x = 0; x < info_.width; ++x)
                        p[y * info_.width + x] = parasdma_pixel(x, y, frame);
                p[0] = static_cast<uint16_t>(frame & 0xFFFF);
                p[1] = static_cast<uint16_t>((frame >> 16) & 0xFFFF);
            }

            timespec now;
            ::clock_gettime(CLOCK_REALTIME, &now);
            {
                std::lock_guard<std::mutex> lock(mutex_);
                parasdma_frame d;
                d.frame = frame;
                d.timestamp_ns = static_cast<uint64_t>(now.tv_sec) * 1000000000ULL + now.tv_nsec;
                d.overruns = overruns_;
                d.slot = slot;
                d.bytes = info_.width * info_.height * info_.bytes_per_pixel;
                state_[slot] = Queued;
                queue_.push_back(d);
            }
            ready_.notify_one();
        }
    }

    parasdma_info info_;
    unsigned periodMs_;
    std::vector<uint8_t> ring_;
    std::vector<State> state_;
    std::deque<parasdma_frame> queue_;
    std::mutex mutex_;
    std::condition_variable ready_;
    std::thread engine_;
    volatile bool stop_;
    uint64_t frame_, overruns_;
    uint32_t next_;
};

} // namespace

DmaSource* DmaSource::create(const std::string& inp)
{
    std::string s = inp;
    const std::string::size_type first = s.find_first_not_of(" \t@");
    s = first == std::string::npos ? std::string() : s.substr(first);
    const std::string::size_type last = s.find_last_not_of(" \t");
    s = last == std::string::npos ? std::string() : s.substr(0, last + 1);

    if(s.compare(0, 3, "sim") == 0)
    {
        unsigned periodMs = 100, bits = 16;
        if(s.size() > 4 && s[3] == ':')
        {
            periodMs = static_cast<unsigned>(std::atoi(s.c_str() + 4));
            const std::string::size_type colon = s.find(':', 4);
            if(colon != std::string::npos)
                bits = static_cast<unsigned>(std::atoi(s.c_str() + colon + 1));
        }
        return new SimDmaSource(periodMs, bits);
    }
    return new KernelDmaSource(s.empty() ? std::string(PARASDMA_DEVICE) : s);
}
