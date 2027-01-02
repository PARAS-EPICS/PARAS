/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_HAL_H
#define PARAS_HAL_H
/**
 * @file Hal.h
 * @brief PARAS HAL: hardware access for drivers, the same API on every target
 *        (docs/HAL.md).
 *
 * The OSAL hides the operating system; the HAL hides the hardware platform:
 *
 *   Region     memory-mapped registers of one device (bounds-checked)
 *   Interrupt  an interrupt line: attach a handler, enable, disable, count
 *   Event      wake a task from an interrupt handler
 *   DmaBuffer  memory a DMA engine can reach: CPU pointer + bus address,
 *              with the cache maintenance done by syncForDevice/syncForCpu
 *   Board      named hardware resources from a board file, so a driver asks
 *              for "axidma0" and never hard-codes addresses or IRQ numbers
 *
 * Backends (one is compiled in, see Hal/README in docs/HAL.md):
 *   sim     host PC: devices are software models (tests, CI, development)
 *   zynqmp  FreeRTOS on ZynqMP: MMIO, GIC-400, Xil_Cache, FreeRTOS semaphores
 *
 * Interrupt handlers run in interrupt context (zynqmp) or on the HAL's
 * interrupt thread (sim). In a handler only: read/write device registers,
 * Event::signalFromIsr(), and the Interrupt's own enable/disable. No
 * locks, no allocation, no logging, no record access.
 */
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace paras {
namespace hal {

/**
 * @brief Interrupt handler: plain function + context (callable from an ISR).
 */
typedef void (*Handler)(void* context);

/**
 * @brief Memory-mapped registers of one device.
 *
 * Offsets are in bytes; accesses outside the region are ignored (write) or read
 * 0 and count a fault.
 */
class Region
{
public:
    /** @brief Regions are made by the backend and deleted by the board. */
    virtual ~Region() {}
    /** @brief The region name (from the board file). */
    const std::string& name() const { return name_; }
    /** @brief The physical address of the region. */
    uint64_t base() const { return base_; }
    /** @brief The size in bytes. */
    uint64_t size() const { return size_; }

    /**
     * @brief Read the 32-bit register at byte `offset`; 0 (and a fault) when
     *        out of range or unaligned.
     */
    uint32_t read32(uint32_t offset)
    {
        if(!inRange(offset)) return 0;
        return doRead32(offset);
    }
    /**
     * @brief Write the 32-bit register at byte `offset`; ignored (and a fault)
     *        when out of range or unaligned.
     */
    void write32(uint32_t offset, uint32_t value)
    {
        if(inRange(offset)) doWrite32(offset, value);
    }
    /** @brief value = (value & ~clear) | set */
    void modify32(uint32_t offset, uint32_t clear, uint32_t set)
    {
        if(inRange(offset)) doWrite32(offset, (doRead32(offset) & ~clear) | set);
    }
    /**
     * @brief Accesses rejected because they were outside the region or
     *        unaligned.
     */
    unsigned long faults() const { return faults_; }

protected:
    /** @brief Made by a backend for `size` bytes at `base`. */
    Region(const std::string& name, uint64_t base, uint64_t size)
        : name_(name), base_(base), size_(size), faults_(0) {}
    /** @brief The backend's read of an in-range, aligned register. */
    virtual uint32_t doRead32(uint32_t offset) = 0;
    /** @brief The backend's write of an in-range, aligned register. */
    virtual void doWrite32(uint32_t offset, uint32_t value) = 0;

private:
    /**
     * @brief True for an aligned offset inside the region; otherwise counts a
     *        fault.
     */
    bool inRange(uint32_t offset)
    {
        if((offset & 3u) != 0 || static_cast<uint64_t>(offset) + 4u > size_)
        {
            ++faults_;
            return false;
        }
        return true;
    }
    std::string name_;
    uint64_t base_, size_;
    unsigned long faults_;
};

/** @brief One interrupt line. */
class Interrupt
{
public:
    /** @brief Interrupts are made by the backend and deleted by the board. */
    virtual ~Interrupt() {}
    /** @brief The line name (from the board file). */
    const std::string& name() const { return name_; }
    /**
     * @brief Platform interrupt number (GIC ID on ZynqMP; the model's line on
     *        sim).
     */
    unsigned number() const { return number_; }

    /** @brief Install the handler (once, before enable()). */
    virtual bool attach(Handler handler, void* context) = 0;
    /**
     * @brief Enable the line (after attach()).
     *
     * @return false when the platform refused
     */
    virtual bool enable() = 0;
    /** @brief Disable the line. */
    virtual void disable() = 0;
    /** @brief Times the handler ran. */
    virtual unsigned long count() const = 0;

protected:
    /** @brief Made by a backend for line `number`. */
    Interrupt(const std::string& name, unsigned number) : name_(name), number_(number) {}

private:
    std::string name_;
    unsigned number_;
};

/** @brief Binary event: an interrupt handler signals, a driver task waits. */
class Event
{
public:
    /** @brief Frees the OS object. */
    virtual ~Event() {}
    virtual void signalFromIsr() = 0;     ///< interrupt context
    virtual void signal() = 0;            ///< task context
    /** @brief true when signalled within timeoutMs (consumes the signal). */
    virtual bool wait(uint32_t timeoutMs) = 0;
};

/**
 * @brief Memory a DMA engine can reach.
 *
 * Allocated cache-line aligned and sized.
 */
class DmaBuffer
{
public:
    /** @brief Frees the memory. */
    virtual ~DmaBuffer() {}
    /** @brief Address the CPU uses. */
    void* cpu() const { return cpu_; }
    /** @brief Address the device uses (physical / bus address). */
    uint64_t bus() const { return bus_; }
    /** @brief Size in bytes. */
    std::size_t size() const { return size_; }

    /**
     * @brief Before the device reads the buffer (CPU wrote it): clean the
     *        cache.
     */
    virtual void syncForDevice(std::size_t offset, std::size_t length) = 0;
    /**
     * @brief After the device wrote the buffer, before the CPU reads it:
     *        invalidate.
     */
    virtual void syncForCpu(std::size_t offset, std::size_t length) = 0;
    void syncForDevice() { syncForDevice(0, size_); }
    void syncForCpu() { syncForCpu(0, size_); }

protected:
    /** @brief Made by a backend. */
    DmaBuffer(void* cpu, uint64_t bus, std::size_t size) : cpu_(cpu), bus_(bus), size_(size) {}

private:
    void* cpu_;
    uint64_t bus_;
    std::size_t size_;
};

/**
 * @brief An I2C bus master, 7-bit addresses, one complete transfer per call
 *        (START, address, data, STOP).
 *
 * Calls from several tasks are serialized by the backend. Up to kMaxTransfer
 * bytes per call.
 */
class I2cBus
{
public:
    static const std::size_t kMaxTransfer = 16;
    /** @brief Buses are made by the backend and deleted by the board. */
    virtual ~I2cBus() {}
    /** @brief The bus name (from the board file). */
    const std::string& name() const { return name_; }
    /**
     * @brief False with error text on NACK, arbitration loss, timeout or a bad
     *        length.
     */
    virtual bool write(uint8_t address, const uint8_t* data, std::size_t length, std::string& error) = 0;
    /**
     * @brief Read `length` bytes from the device at `address`.
     *
     * @return false with `error` on NACK, arbitration loss, timeout or a bad length
     */
    virtual bool read(uint8_t address, uint8_t* data, std::size_t length, std::string& error) = 0;

protected:
    /** @brief Made by a backend. */
    explicit I2cBus(const std::string& name) : name_(name) {}

private:
    std::string name_;
};

/* A device described in the board file:
 *   [axidma0]
 *   compatible = xlnx,axi-dma-7.1
 *   regs       = 0x80000000 0x10000
 *   irq.mm2s   = 121
 *   irq.s2mm   = 122
 *   driver     = axidma-loopback dma0
 * Keys are free-form; drivers and backends read the ones they need. */
/**
 * @brief One [section] of the board file: the device's name and its keys, e.g.
 *     [adc0]
 *     regs   = 0xA0010000 0x10000
 *     irq    = 123
 *     driver = adc adc0
 * Drivers read their keys with value()/number(); the HAL itself uses
 * regs, irq and the other resource keys.
 */
struct DeviceDesc
{
    std::string name;
    std::map<std::string, std::string> keys;

    std::string value(const std::string& key, const std::string& fallback = std::string()) const;
    /** @brief Numbers: decimal or 0x hex. */
    bool number(const std::string& key, uint64_t& out) const;
};

/* The board: devices from board files, resources created on demand. */
/**
 * @brief The loaded board file: every device by name, and the resources the HAL
 *        created for them (regions, interrupts). board() is the one Board of
 *        the program; st.cmd loads it (halLoadBoard) before the drivers are
 *        created.
 */
class Board
{
public:
    /**
     * @brief Add the devices of a board file (may be called more than once).
     */
    bool loadFile(const std::string& path, std::string& error);
    bool loadText(const std::string& text, const std::string& sourceName, std::string& error);

    const DeviceDesc* device(const std::string& name) const;
    std::vector<std::string> devices() const;

    /**
     * @brief "regs = \<base> \<size>" of the device, mapped by the backend.
     *
     * Owned by the board; the same object is returned on every call.
     */
    Region* region(const std::string& device, std::string& error, const std::string& key = "regs");
    /** @brief "irq.\<line> = \<number>" (or "irq = \<n>" with line ""). */
    Interrupt* interrupt(const std::string& device, const std::string& line, std::string& error);
    /**
     * @brief "i2c = \<controller>" (ZynqMP: 0 = PS I2C0, 1 = PS I2C1; optional
     *        "i2c.hz" bus clock, default 100000, and "i2c.ref_hz" controller
     *        clock).
     */
    I2cBus* i2c(const std::string& device, std::string& error, const std::string& key = "i2c");

    /** @brief Name of the compiled-in backend ("sim", "zynqmp"). */
    const char* backend() const;
    /**
     * @brief Human-readable list of devices and resources (shell: dbior, as
     *        part of the "driver" report).
     */
    std::string report() const;

private:
    std::map<std::string, DeviceDesc> devices_;
    std::map<std::string, Region*> regions_;
    std::map<std::string, Interrupt*> interrupts_;
    std::map<std::string, I2cBus*> i2c_;
};

/** @brief The process-wide board. */
Board& board();

/**
 * @brief Allocate DMA memory (nullptr on failure).
 *
 * Freed with delete.
 */
DmaBuffer* allocDmaBuffer(std::size_t size);
Event* createEvent();
/** @brief True inside an interrupt handler. */
bool inInterrupt();

// ---- backend interface (implemented once per backend) ----
namespace backend {
const char* name();
Region* createRegion(const DeviceDesc& device, const std::string& key, uint64_t base, uint64_t size,
                     std::string& error);
Interrupt* createInterrupt(const DeviceDesc& device, const std::string& line, unsigned number,
                           std::string& error);
DmaBuffer* allocDmaBuffer(std::size_t size);
Event* createEvent();
bool inInterrupt();
I2cBus* createI2c(const DeviceDesc& device, const std::string& key, unsigned controller, std::string& error);
} // namespace backend

} // namespace hal
} // namespace paras

#endif // PARAS_HAL_H
