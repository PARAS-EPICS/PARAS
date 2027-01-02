// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file HalSim.cpp
 * @brief PARAS HAL, sim backend (host builds).
 *
 * See HalSim.h.
 */
#include "HalSim.h"

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <stdlib.h>
#include <cstring>
#include <map>
#include <mutex>
#include <thread>
#include <vector>
#if defined(__linux__)
#include <pthread.h>
#endif

namespace paras {
namespace hal {
namespace sim {

namespace {

typedef std::chrono::steady_clock Clock;

/**
 * @brief A simulated interrupt line: its number, the handler attached and
 *        whether it is enabled and asserted.
 */
struct Line
{
    unsigned number = 0;
    Handler handler = 0;
    void* context = 0;
    bool enabled = false;
    bool level = false;
    unsigned long count = 0;
    unsigned long burst = 0;     ///< dispatches while the level never dropped
};

/** @brief A model function to run at time `due` (runAfter()). */
struct Timer
{
    Clock::time_point due;
    unsigned long seq;
    Model* model;
    std::function<void()> fn;
};

/** @brief A model and the lock its register accesses run under. */
struct ModelEntry
{
    Model* model = 0;
    std::recursive_mutex* lock = 0;
};

/**
 * @brief A simulated DMA buffer: its bus address, size and the device-side
 *        copy.
 */
struct Buffer
{
    uint64_t bus;
    std::size_t size;
    uint8_t* device;
};

/**
 * @brief All backend state.
 *
 * Never destroyed: the thread may run until exit.
 */
struct State
{
    std::mutex mutex;                       ///< lines, timers, buffers (never held while calling out)
    std::condition_variable wake;
    std::condition_variable quiet;          ///< idle() waiters
    std::map<unsigned, Line> lines;
    std::vector<Timer> timers;
    unsigned long timerSeq = 0;
    bool busy = false;                      ///< the thread is running a timer or a handler
    std::thread* thread = 0;

    std::map<std::string, ModelFactory> factories;
    std::map<std::string, ModelEntry> modelsByDevice;
    std::map<Model*, std::recursive_mutex*> locks;

    std::map<uint64_t, Buffer> buffers;     ///< by bus address
    uint64_t nextBus = 0x10000000ull;
};

/** @brief The simulator's state (never destroyed). */
State& state()
{
    static State* s = new State();
    return *s;
}

thread_local bool t_inInterrupt = false;

/**
 * @brief Whether any simulated interrupt is pending (enabled, asserted, with a
 *        handler) or any timer is due; next is the earliest future timer.
 */
bool pendingLocked(State& s, Clock::time_point now, Clock::time_point& next, bool& haveNext)
{
    haveNext = false;
    for(std::map<unsigned, Line>::iterator it = s.lines.begin(); it != s.lines.end(); ++it)
        if(it->second.enabled && it->second.level && it->second.handler != 0)
            return true;
    for(std::size_t k = 0; k < s.timers.size(); ++k)
    {
        if(s.timers[k].due <= now)
            return true;
        if(!haveNext || s.timers[k].due < next)
        {
            next = s.timers[k].due;
            haveNext = true;
        }
    }
    return false;
}

/**
 * @brief The sim scheduler thread (named "HalSim"): runs the models' timed
 *        actions (runAfter) in time order, and delivers interrupts to the
 *        handlers drivers attached, as hardware would.
 *
 * Drivers cannot tell it from a real board.
 */
void threadMain()
{
#if defined(__linux__)
    /* Without a name it shows as the thread that first used the simulator
     * (often the driver start task, "DrvStart"). It keeps that task's
     * scheduling: simulated interrupts run at least as high as their
     * drivers, as real ones do. */
    pthread_setname_np(pthread_self(), "HalSim");
#endif
    State& s = state();
    std::unique_lock<std::mutex> g(s.mutex);
    for(;;)
    {
        Clock::time_point next;
        bool haveNext = false;
        const Clock::time_point now = Clock::now();
        if(!pendingLocked(s, now, next, haveNext))
        {
            s.busy = false;
            s.quiet.notify_all();
            if(haveNext)
                s.wake.wait_until(g, next);
            else
                s.wake.wait(g);
            continue;
        }
        s.busy = true;

        /* Interrupts first (as the GIC preempts the models' "hardware"). */
        Line* fire = 0;
        for(std::map<unsigned, Line>::iterator it = s.lines.begin(); it != s.lines.end(); ++it)
            if(it->second.enabled && it->second.level && it->second.handler != 0)
            {
                fire = &it->second;
                break;
            }
        if(fire != 0)
        {
            const Handler h = fire->handler;
            void* ctx = fire->context;
            ++fire->count;
            if(++fire->burst > 100000)
            {
                fire->enabled = false;
                std::fprintf(stderr, "HAL sim: interrupt %u stays asserted after 100000 handler runs "
                             "(the handler does not acknowledge it): line disabled\n", fire->number);
                continue;
            }
            g.unlock();
            t_inInterrupt = true;
            h(ctx);
            t_inInterrupt = false;
            g.lock();
            continue;
        }

        /* The earliest due timer. */
        std::size_t pick = 0;
        for(std::size_t k = 1; k < s.timers.size(); ++k)
            if(s.timers[k].due < s.timers[pick].due ||
               (s.timers[k].due == s.timers[pick].due && s.timers[k].seq < s.timers[pick].seq))
                pick = k;
        Timer t = s.timers[pick];
        s.timers.erase(s.timers.begin() + static_cast<long>(pick));
        std::recursive_mutex* lock = s.locks[t.model];
        g.unlock();
        if(lock != 0)
        {
            std::lock_guard<std::recursive_mutex> m(*lock);
            t.fn();
        }
        else
            t.fn();
        g.lock();
    }
}

/**
 * @brief Start the simulator thread (timers and interrupt delivery) on first
 *        use.
 */
void ensureThread()
{
    State& s = state();
    std::lock_guard<std::mutex> g(s.mutex);
    if(s.thread == 0)
    {
        s.thread = new std::thread(&threadMain);
        s.thread->detach();
    }
}

// ---- default model: a register file ----
/**
 * @brief The default model: a plain register file (what is written reads back).
 */
class RamModel : public Model
{
public:
    /**
     * @brief A plain register file of `words` registers (the default model).
     */
    explicit RamModel(std::size_t words) : regs_(words, 0) {}
    uint32_t read32(uint32_t offset) override
    {
        return offset / 4 < regs_.size() ? regs_[offset / 4] : 0;
    }
    void write32(uint32_t offset, uint32_t value) override
    {
        if(offset / 4 < regs_.size())
            regs_[offset / 4] = value;
    }
    std::string report() const override { return "register file"; }

private:
    std::vector<uint32_t> regs_;
};

/* ---- resources ------------------------------------------------------------- */
/**
 * @brief A Region whose registers are a model's, accessed under the model lock.
 */
class SimRegion : public Region
{
public:
    /** @brief A region of `size` bytes at `base` backed by `model`. */
    SimRegion(const std::string& name, uint64_t base, uint64_t size, Model* model, std::recursive_mutex* lock)
        : Region(name, base, size), model_(model), lock_(lock) {}

protected:
    uint32_t doRead32(uint32_t offset) override
    {
        std::lock_guard<std::recursive_mutex> g(*lock_);
        return model_->read32(offset);
    }
    void doWrite32(uint32_t offset, uint32_t value) override
    {
        std::lock_guard<std::recursive_mutex> g(*lock_);
        model_->write32(offset, value);
    }

private:
    Model* model_;
    std::recursive_mutex* lock_;
};

/** @brief A simulated interrupt line, raised by models with setLevel(). */
class SimInterrupt : public Interrupt
{
public:
    /** @brief Line `number`, registered with the simulator. */
    SimInterrupt(const std::string& name, unsigned number) : Interrupt(name, number)
    {
        State& s = state();
        std::lock_guard<std::mutex> g(s.mutex);
        s.lines[number].number = number;
    }
    bool attach(Handler handler, void* context) override
    {
        if(handler == 0)
            return false;
        ensureThread();
        State& s = state();
        std::lock_guard<std::mutex> g(s.mutex);
        Line& l = s.lines[number()];
        if(l.handler != 0)
            return false;            // one handler per line
        l.handler = handler;
        l.context = context;
        return true;
    }
    bool enable() override
    {
        State& s = state();
        std::lock_guard<std::mutex> g(s.mutex);
        Line& l = s.lines[number()];
        if(l.handler == 0)
            return false;
        l.enabled = true;
        l.burst = 0;
        s.wake.notify_all();
        return true;
    }
    void disable() override
    {
        State& s = state();
        std::lock_guard<std::mutex> g(s.mutex);
        s.lines[number()].enabled = false;
    }
    unsigned long count() const override
    {
        State& s = state();
        std::lock_guard<std::mutex> g(s.mutex);
        return s.lines[number()].count;
    }
};

/** @brief Event on the host: a mutex, a condition variable and a flag. */
class SimEvent : public Event
{
public:
    void signalFromIsr() override { signal(); }
    void signal() override
    {
        std::lock_guard<std::mutex> g(mutex_);
        set_ = true;
        cv_.notify_one();
    }
    bool wait(uint32_t timeoutMs) override
    {
        std::unique_lock<std::mutex> g(mutex_);
        if(!cv_.wait_for(g, std::chrono::milliseconds(timeoutMs), [this]() { return set_; }))
            return false;
        set_ = false;
        return true;
    }

private:
    std::mutex mutex_;
    std::condition_variable cv_;
    bool set_ = false;
};

const std::size_t kLine = 64;

/**
 * @brief A DMA buffer with separate CPU and device copies, so a missing sync
 *        shows up as stale data, as on real hardware.
 */
class SimDmaBuffer : public DmaBuffer
{
public:
    /** @brief A buffer of `size` bytes at bus address `bus`. */
    SimDmaBuffer(uint8_t* cpu, uint8_t* device, uint64_t bus, std::size_t size)
        : DmaBuffer(cpu, bus, size), device_(device) {}
    /**
     * @brief Unregisters the buffer from the simulator and frees both copies.
     */
    ~SimDmaBuffer() override
    {
        State& s = state();
        {
            std::lock_guard<std::mutex> g(s.mutex);
            s.buffers.erase(bus());
        }
        std::free(cpu());
        std::free(device_);
    }
    void syncForDevice(std::size_t offset, std::size_t length) override
    {
        range(offset, length);
        std::memcpy(device_ + offset, static_cast<uint8_t*>(cpu()) + offset, length);
    }
    void syncForCpu(std::size_t offset, std::size_t length) override
    {
        range(offset, length);
        std::memcpy(static_cast<uint8_t*>(cpu()) + offset, device_ + offset, length);
    }

private:
    /** @brief Whole cache lines, as the hardware does them. */
    void range(std::size_t& offset, std::size_t& length) const
    {
        if(offset >= size())
        {
            length = 0;
            return;
        }
        const std::size_t end = offset + length > size() ? size() : offset + length;
        offset &= ~(kLine - 1);
        length = ((end + kLine - 1) & ~(kLine - 1)) - offset;
        if(offset + length > size())
            length = size() - offset;
    }
    uint8_t* device_;
};

} // namespace

/* ---- model services ------------------------------------------------------- */
bool registerModel(const std::string& name, ModelFactory factory)
{
    State& s = state();
    std::lock_guard<std::mutex> g(s.mutex);
    return s.factories.insert(std::make_pair(name, factory)).second;
}

/**
 * @brief A model drives an interrupt line high or low; the handler runs when
 *        the line is asserted and the interrupt is enabled.
 */
void setLevel(unsigned line, bool asserted)
{
    State& s = state();
    std::lock_guard<std::mutex> g(s.mutex);
    Line& l = s.lines[line];
    l.number = line;
    if(!asserted)
        l.burst = 0;
    l.level = asserted;
    if(asserted)
        s.wake.notify_all();
}

uint8_t* deviceMemory(uint64_t bus, std::size_t length)
{
    State& s = state();
    std::lock_guard<std::mutex> g(s.mutex);
    std::map<uint64_t, Buffer>::iterator it = s.buffers.upper_bound(bus);
    if(it == s.buffers.begin())
        return 0;
    --it;
    const Buffer& b = it->second;
    if(bus < b.bus || bus + length > b.bus + b.size)
        return 0;
    return b.device + (bus - b.bus);
}

void runAfter(Model* model, uint32_t delayUs, const std::function<void()>& fn)
{
    ensureThread();
    State& s = state();
    std::lock_guard<std::mutex> g(s.mutex);
    Timer t;
    t.due = Clock::now() + std::chrono::microseconds(delayUs);
    t.seq = ++s.timerSeq;
    t.model = model;
    t.fn = fn;
    s.timers.push_back(t);
    s.wake.notify_all();
}

Model* modelOf(const std::string& device)
{
    State& s = state();
    std::lock_guard<std::mutex> g(s.mutex);
    std::map<std::string, ModelEntry>::iterator it = s.modelsByDevice.find(device);
    return it == s.modelsByDevice.end() ? 0 : it->second.model;
}

/**
 * @brief Wait until no simulated work is due and no interrupt pending (tests).
 */
bool idle(uint32_t timeoutMs)
{
    State& s = state();
    std::unique_lock<std::mutex> g(s.mutex);
    const Clock::time_point until = Clock::now() + std::chrono::milliseconds(timeoutMs);
    for(;;)
    {
        Clock::time_point next;
        bool haveNext = false;
        if(!s.busy && !pendingLocked(s, Clock::now(), next, haveNext) && !haveNext)
            return true;
        if(s.quiet.wait_until(g, haveNext && next < until ? next : until) == std::cv_status::timeout &&
           Clock::now() >= until)
            return false;
    }
}

} // namespace sim

/* ---- backend interface ---------------------------------------------------- */
namespace backend {

/** @brief The backend's name. */
const char* name() { return "sim"; }

namespace {

/** @brief The model of a device, created on first use (region or I2C bus). */
sim::ModelEntry ensureModel(const DeviceDesc& device, uint64_t size, std::string& error)
{
    sim::State& s = sim::state();
    sim::ModelEntry entry;
    {
        std::lock_guard<std::mutex> g(s.mutex);
        std::map<std::string, sim::ModelEntry>::iterator have = s.modelsByDevice.find(device.name);
        if(have != s.modelsByDevice.end())
            entry = have->second;
    }
    if(entry.model == 0)
    {
        const std::string modelName = device.value("sim.model", "ram");
        sim::ModelFactory factory = 0;
        {
            std::lock_guard<std::mutex> g(s.mutex);
            std::map<std::string, sim::ModelFactory>::iterator f = s.factories.find(modelName);
            if(f != s.factories.end())
                factory = f->second;
        }
        if(factory != 0)
            entry.model = factory(device, error);
        else if(modelName == "ram")
            entry.model = new sim::RamModel(static_cast<std::size_t>(size > (1u << 20) ? (1u << 20) : size) / 4);
        else
            error = device.name + ": no sim model '" + modelName + "' (sim.model)";
        if(entry.model == 0)
            return entry;
        entry.lock = new std::recursive_mutex();
        std::lock_guard<std::mutex> g(s.mutex);
        s.modelsByDevice[device.name] = entry;
        s.locks[entry.model] = entry.lock;
    }
    return entry;
}

/** @brief An I2cBus that talks to a model implementing sim::I2cModel. */
class SimI2c : public I2cBus
{
public:
    /** @brief A bus named `name` to `model`, called under `lock`. */
    SimI2c(const std::string& name, sim::I2cModel* model, std::recursive_mutex* lock)
        : I2cBus(name), model_(model), lock_(lock) {}

    bool write(uint8_t address, const uint8_t* data, std::size_t length, std::string& error) override
    {
        if(!check(length, error))
            return false;
        std::lock_guard<std::recursive_mutex> g(*lock_);
        if(!model_->i2cWrite(address, data, length))
            return nack(address, error);
        return true;
    }
    bool read(uint8_t address, uint8_t* data, std::size_t length, std::string& error) override
    {
        if(!check(length, error))
            return false;
        std::lock_guard<std::recursive_mutex> g(*lock_);
        if(!model_->i2cRead(address, data, length))
            return nack(address, error);
        return true;
    }

private:
    /**
     * @brief Check a transfer length (1..kMaxTransfer).
     *
     * @return false with `error` otherwise
     */
    bool check(std::size_t length, std::string& error)
    {
        if(length == 0 || length > kMaxTransfer)
        {
            error = name() + ": transfer of " + std::to_string(length) + " bytes (1.." +
                    std::to_string(kMaxTransfer) + ")";
            return false;
        }
        return true;
    }
    /**
     * @brief Report that `address` did not acknowledge.
     *
     * @return false
     */
    bool nack(uint8_t address, std::string& error)
    {
        char t[96];
        std::snprintf(t, sizeof(t), ": no ACK from 0x%02X", address);
        error = name() + t;
        return false;
    }
    sim::I2cModel* model_;
    std::recursive_mutex* lock_;
};

} // namespace

/**
 * @brief A simulated region for a device's register range `key`, backed by its
 *        model (sim.model) or a plain register file.
 */
Region* createRegion(const DeviceDesc& device, const std::string& key, uint64_t base, uint64_t size,
                     std::string& error)
{
    sim::ModelEntry entry = ensureModel(device, size, error);
    if(entry.model == 0)
        return 0;
    return new sim::SimRegion(device.name + "/" + key, base, size, entry.model, entry.lock);
}

I2cBus* createI2c(const DeviceDesc& device, const std::string& key, unsigned controller, std::string& error)
{
    sim::ModelEntry entry = ensureModel(device, 0x1000, error);
    if(entry.model == 0)
        return 0;
    sim::I2cModel* target = dynamic_cast<sim::I2cModel*>(entry.model);
    if(target == 0)
    {
        error = device.name + ": sim model '" + device.value("sim.model", "ram") + "' has no I2C side (" + key + ")";
        return 0;
    }
    return new SimI2c("sim-i2c" + std::to_string(controller), target, entry.lock);
}

Interrupt* createInterrupt(const DeviceDesc& device, const std::string& line, unsigned number, std::string& error)
{
    (void)error;
    return new sim::SimInterrupt(device.name + (line.empty() ? "" : "." + line), number);
}

/**
 * @brief A simulated DMA buffer with its own bus address, a 4 KiB guard gap
 *        between buffers, and different garbage on each side so stale data
 *        shows as a mismatch.
 */
DmaBuffer* allocDmaBuffer(std::size_t size)
{
    if(size == 0)
        return 0;
    const std::size_t rounded = (size + sim::kLine - 1) & ~(sim::kLine - 1);
    uint8_t* cpu = static_cast<uint8_t*>(::aligned_alloc(sim::kLine, rounded));
    uint8_t* device = static_cast<uint8_t*>(::aligned_alloc(sim::kLine, rounded));
    if(cpu == 0 || device == 0)
    {
        std::free(cpu);
        std::free(device);
        return 0;
    }
    /* Different garbage on each side: stale data shows up as a mismatch. */
    std::memset(cpu, 0xA5, rounded);
    std::memset(device, 0x5A, rounded);
    sim::State& s = sim::state();
    std::lock_guard<std::mutex> g(s.mutex);
    const uint64_t bus = s.nextBus;
    s.nextBus += (rounded + 0xFFFu + 0x1000u) & ~0xFFFull;   // 4 KiB guard gap between buffers
    sim::Buffer b = { bus, rounded, device };
    s.buffers[bus] = b;
    return new sim::SimDmaBuffer(cpu, device, bus, rounded);
}

/** @brief A new simulated Event. */
Event* createEvent() { return new sim::SimEvent(); }

bool inInterrupt() { return sim::t_inInterrupt; }

} // namespace backend
} // namespace hal
} // namespace paras
