// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file HalZynqMP.cpp
 * @brief PARAS HAL, zynqmp backend: FreeRTOS on the ZynqMP Cortex-A53 (EL3), as
 *        built by paras-thirdparty zynqmp/ (FREERTOS_PORT=ZYNQMP).
 *
 *   Region     volatile 32-bit MMIO (Xil_In32/Xil_Out32). The Xilinx A53
 *              translation table maps the PL windows (0x80000000.., the
 *              M_AXI_HPM0/1 ports) as device memory, physical = virtual.
 *   Interrupt  GIC-400 through the FreeRTOS port: xPortInstallInterruptHandler,
 *              XScuGic_SetPriorityTriggerType, vPortEnableInterrupt. Level
 *              high by default (AXI IP interrupt outputs are level). The
 *              priority must not be more urgent than
 *              configMAX_API_CALL_INTERRUPT_PRIORITY, or ...FromISR calls are
 *              not allowed: default 20 (board key irq.priority, 18..30).
 *   Event      FreeRTOS binary semaphore (xSemaphoreGiveFromISR +
 *              portYIELD_FROM_ISR).
 *   DmaBuffer  cache-line aligned heap memory; DDR is identity mapped, so the
 *              bus address is the pointer. syncForDevice = Xil_DCacheFlushRange
 *              (clean), syncForCpu = Xil_DCacheInvalidateRange, on whole
 *              64-byte lines (the buffer is aligned and sized to lines, so an
 *              invalidate never discards a neighbour's data).
 */
#include "Hal.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

extern "C" {
#include "FreeRTOS.h"
#include "semphr.h"
#include "task.h"
#include "xil_cache.h"
#include "xil_io.h"
#include "xscugic.h"
#include "xil_printf.h"
extern XScuGic xInterruptController;      ///< port/tick_generic_timer.c
}

namespace paras {
namespace hal {
namespace {

const std::size_t kLine = 64;
const unsigned kDefaultPriority = 20;
const unsigned kLowestPriority = 30;      ///< the tick uses the lowest usable one (31 - 1)

volatile unsigned g_irqDepth = 0;

/**
 * @brief A level interrupt whose handler does not clear the source fires again
 *        at once: the CPU never leaves interrupt context, so no task runs (no
 *        console, no ping) and nothing is printed.
 *
 * A device line at priority 20 also keeps the tick (priority 30) from running,
 * so "this many handler runs within one tick" catches it: the line is disabled
 * and reported.
 */
const unsigned long kStormRunsPerTick = 20000;

/**
 * @brief A Region of memory-mapped registers at their physical address
 *        (Xil_In32/Xil_Out32).
 */
class ZynqRegion : public Region
{
public:
    /** @brief A region of `size` bytes at physical address `base`. */
    ZynqRegion(const std::string& name, uint64_t base, uint64_t size) : Region(name, base, size) {}

protected:
    uint32_t doRead32(uint32_t offset) override
    {
        return Xil_In32(static_cast<UINTPTR>(base() + offset));
    }
    void doWrite32(uint32_t offset, uint32_t value) override
    {
        Xil_Out32(static_cast<UINTPTR>(base() + offset), value);
    }
};

/**
 * @brief An interrupt line of the ZynqMP GIC (through the Xilinx interrupt
 *        controller driver).
 */
class ZynqInterrupt : public Interrupt
{
public:
    /** @brief GIC line `number` at `priority`, edge- or level-triggered. */
    ZynqInterrupt(const std::string& name, unsigned number, unsigned priority, bool edge)
        : Interrupt(name, number), priority_(priority), edge_(edge), handler_(0), context_(0), count_(0),
          installed_(false) {}

    bool attach(Handler handler, void* context) override
    {
        if(handler == 0 || installed_ || number() >= XSCUGIC_MAX_NUM_INTR_INPUTS)
            return false;
        handler_ = handler;
        context_ = context;
        if(xPortInstallInterruptHandler(static_cast<uint8_t>(number()),
                                        reinterpret_cast<XInterruptHandler>(&ZynqInterrupt::trampoline),
                                        this) != pdPASS)
            return false;
        /* Trigger: 1 = active-high level, 3 = rising edge (GIC-400 ICFGR). */
        XScuGic_SetPriorityTriggerType(&xInterruptController, number(),
                                       static_cast<uint8_t>(priority_ << portPRIORITY_SHIFT), edge_ ? 3 : 1);
        installed_ = true;
        return true;
    }
    bool enable() override
    {
        if(!installed_)
            return false;
        vPortEnableInterrupt(static_cast<uint8_t>(number()));
        return true;
    }
    void disable() override
    {
        if(installed_)
            vPortDisableInterrupt(static_cast<uint8_t>(number()));
    }
    unsigned long count() const override { return count_; }

private:
    /**
     * @brief The handler installed in the GIC: counts the interrupt, detects an
     *        interrupt storm (too many in one tick) and calls the driver's
     *        handler.
     */
    static void trampoline(void* ref)
    {
        ZynqInterrupt* self = static_cast<ZynqInterrupt*>(ref);
        const TickType_t tick = xTaskGetTickCountFromISR();
        if(tick != self->stormTick_)
        {
            self->stormTick_ = tick;
            self->stormRuns_ = 0;
        }
        else if(++self->stormRuns_ > kStormRunsPerTick)
        {
            vPortDisableInterrupt(static_cast<uint8_t>(self->number()));
            xil_printf("\r\n*** HAL: interrupt %u (%s) fires continuously: its handler does not clear the "
                       "source. Line disabled.\r\n", self->number(), self->name().c_str());
            return;
        }
        g_irqDepth = g_irqDepth + 1;
        self->count_ = self->count_ + 1;
        self->handler_(self->context_);
        g_irqDepth = g_irqDepth - 1;
    }

    unsigned priority_;
    bool edge_;
    Handler handler_;
    void* context_;
    volatile unsigned long count_;
    bool installed_;
    TickType_t stormTick_ = 0;
    unsigned long stormRuns_ = 0;
};

/** @brief Event on a FreeRTOS binary semaphore. */
class ZynqEvent : public Event
{
public:
    /** @brief Creates the semaphore. */
    ZynqEvent() : sem_(xSemaphoreCreateBinary()) {}
    /** @brief Deletes the semaphore. */
    ~ZynqEvent() override
    {
        if(sem_ != 0)
            vSemaphoreDelete(sem_);
    }
    /** @brief True when the semaphore was created. */
    bool ok() const { return sem_ != 0; }
    void signalFromIsr() override
    {
        BaseType_t woken = pdFALSE;
        xSemaphoreGiveFromISR(sem_, &woken);
        portYIELD_FROM_ISR(woken);
    }
    void signal() override { xSemaphoreGive(sem_); }
    bool wait(uint32_t timeoutMs) override
    {
        const TickType_t ticks = timeoutMs == 0xFFFFFFFFu ? portMAX_DELAY : pdMS_TO_TICKS(timeoutMs);
        return xSemaphoreTake(sem_, ticks == 0 && timeoutMs != 0 ? 1 : ticks) == pdTRUE;
    }

private:
    SemaphoreHandle_t sem_;
};

/**
 * @brief A DMA buffer in ordinary RAM, cache-line aligned; the caches are
 *        cleaned or invalidated explicitly (syncForDevice()/syncForCpu()).
 */
class ZynqDmaBuffer : public DmaBuffer
{
public:
    /** @brief `aligned` inside the allocation `raw`, `size` bytes. */
    ZynqDmaBuffer(uint8_t* raw, uint8_t* aligned, std::size_t size)
        : DmaBuffer(aligned, reinterpret_cast<uintptr_t>(aligned), size), raw_(raw) {}
    /** @brief Frees the allocation. */
    ~ZynqDmaBuffer() override { std::free(raw_); }

    void syncForDevice(std::size_t offset, std::size_t length) override
    {
        if(lines(offset, length))
            Xil_DCacheFlushRange(reinterpret_cast<INTPTR>(static_cast<uint8_t*>(cpu()) + offset), length);
    }
    void syncForCpu(std::size_t offset, std::size_t length) override
    {
        if(lines(offset, length))
            Xil_DCacheInvalidateRange(reinterpret_cast<INTPTR>(static_cast<uint8_t*>(cpu()) + offset), length);
    }

private:
    /**
     * @brief Round a range out to whole cache lines, clipped to the buffer.
     *
     * @return false when the range is empty or outside
     */
    bool lines(std::size_t& offset, std::size_t& length) const
    {
        if(offset >= size() || length == 0)
            return false;
        const std::size_t end = offset + length > size() ? size() : offset + length;
        offset &= ~(kLine - 1);
        length = ((end + kLine - 1) & ~(kLine - 1)) - offset;
        return true;
    }
    uint8_t* raw_;
};

/**
 * @brief PS I2C controller (Cadence), master, polled.
 *
 * Transfers of up to 16 bytes (one FIFO), which is all a register-programming
 * bus needs (CLK104: 4-byte bridge writes). One object per controller, shared
 * by every device on it.
 */
class ZynqI2c : public I2cBus
{
public:
    /** @brief Register offsets of the Cadence I2C controller. */
    enum
    {
        CR = 0x00, SR = 0x04, ADDR = 0x08, DATA = 0x0C, ISR = 0x10, XFER = 0x14, TO = 0x1C, IDR = 0x28
    };
    /** @brief Control register bits. */
    enum
    {
        CR_RW = 1u << 0, CR_MS = 1u << 1, CR_NEA = 1u << 2, CR_ACKEN = 1u << 3, CR_CLR_FIFO = 1u << 6
    };
    /** @brief Interrupt status bits. */
    enum
    {
        IS_COMP = 1u << 0, IS_NACK = 1u << 2, IS_TO = 1u << 3, IS_RX_OVF = 1u << 5, IS_TX_OVF = 1u << 6,
        IS_RX_UNF = 1u << 7, IS_ARB_LOST = 1u << 9, IS_ALL = 0x2FFu
    };

    /**
     * @brief The controller at `base`, clocked at `refHz`; picks the divisors
     *        for the fastest SCL not above `busHz`.
     */
    ZynqI2c(const std::string& name, UINTPTR base, uint32_t refHz, uint32_t busHz)
        : I2cBus(name), base_(base), mutex_(xSemaphoreCreateMutex()), divisors_(0), actualHz_(0)
    {
        /* SCL = ref / (22 * (a + 1) * (b + 1)), a 0..3, b 0..63: fastest not above busHz. */
        for(uint32_t a = 0; a < 4; ++a)
            for(uint32_t b = 0; b < 64; ++b)
            {
                const uint32_t hz = refHz / (22u * (a + 1u) * (b + 1u));
                if(hz <= busHz && hz > actualHz_)
                {
                    actualHz_ = hz;
                    divisors_ = (a << 14) | (b << 8);
                }
            }
        Xil_Out32(base_ + IDR, IS_ALL);
    }

    /** @brief The SCL frequency actually set. */
    uint32_t actualHz() const { return actualHz_; }

    bool write(uint8_t address, const uint8_t* data, std::size_t length, std::string& error) override
    {
        if(!check(length, error))
            return false;
        Lock lock(mutex_);
        Xil_Out32(base_ + CR, divisors_ | CR_ACKEN | CR_NEA | CR_MS | CR_CLR_FIFO);
        Xil_Out32(base_ + ISR, Xil_In32(base_ + ISR));
        for(std::size_t i = 0; i < length; ++i)
            Xil_Out32(base_ + DATA, data[i]);
        Xil_Out32(base_ + ADDR, address);                   // starts the transfer
        return finish(address, error);
    }

    bool read(uint8_t address, uint8_t* data, std::size_t length, std::string& error) override
    {
        if(!check(length, error))
            return false;
        Lock lock(mutex_);
        Xil_Out32(base_ + CR, divisors_ | CR_ACKEN | CR_NEA | CR_MS | CR_CLR_FIFO | CR_RW);
        Xil_Out32(base_ + ISR, Xil_In32(base_ + ISR));
        Xil_Out32(base_ + XFER, static_cast<uint32_t>(length));
        Xil_Out32(base_ + ADDR, address);
        if(!finish(address, error))
            return false;
        for(std::size_t i = 0; i < length; ++i)
            data[i] = static_cast<uint8_t>(Xil_In32(base_ + DATA));
        return true;
    }

private:
    /** @brief Holds the bus mutex for its scope. */
    struct Lock
    {
        /** @brief Take the mutex. */
        explicit Lock(SemaphoreHandle_t m) : m_(m) { xSemaphoreTake(m_, portMAX_DELAY); }
        /** @brief Give the mutex. */
        ~Lock() { xSemaphoreGive(m_); }
        SemaphoreHandle_t m_;
    };

    /**
     * @brief Check a transfer length (1..16).
     *
     * @return false with `error` otherwise
     */
    bool check(std::size_t length, std::string& error)
    {
        if(length == 0 || length > kMaxTransfer)
        {
            error = name() + ": transfer of " + std::to_string(length) + " bytes (1..16)";
            return false;
        }
        return true;
    }

    /** @brief Wait for completion: 20 ms is ~200 bytes at 100 kHz. */
    bool finish(uint8_t address, std::string& error)
    {
        const TickType_t start = xTaskGetTickCount();
        for(unsigned spin = 0;; ++spin)
        {
            const uint32_t is = Xil_In32(base_ + ISR);
            const uint32_t bad = is & (IS_NACK | IS_ARB_LOST | IS_TO | IS_RX_OVF | IS_TX_OVF | IS_RX_UNF);
            if(bad != 0 || (is & IS_COMP) != 0)
            {
                Xil_Out32(base_ + ISR, is);
                if(bad == 0)
                    return true;
                char t[96];
                std::snprintf(t, sizeof(t), ": 0x%02X %s (ISR 0x%03lx)", address,
                              (bad & IS_NACK) ? "no ACK" : (bad & IS_ARB_LOST) ? "arbitration lost" : "bus error",
                              static_cast<unsigned long>(is));
                error = name() + t;
                Xil_Out32(base_ + CR, divisors_ | CR_CLR_FIFO);    // drop what is left, back to idle
                return false;
            }
            if(xTaskGetTickCount() - start > pdMS_TO_TICKS(20))
            {
                char t[64];
                std::snprintf(t, sizeof(t), ": 0x%02X timeout", address);
                error = name() + t;
                Xil_Out32(base_ + CR, divisors_ | CR_CLR_FIFO);
                return false;
            }
            if(spin > 50)
                vTaskDelay(1);                              // a 4-byte transfer is ~0.4 ms
        }
    }

    UINTPTR base_;
    SemaphoreHandle_t mutex_;
    uint32_t divisors_;
    uint32_t actualHz_;
};

} // namespace

namespace backend {

/** @brief The backend's name. */
const char* name() { return "zynqmp"; }

/**
 * @brief A region for a device's register range: the physical range must be
 *        32-bit aligned and below 1 TiB.
 *
 * @return null with `error` otherwise
 */
Region* createRegion(const DeviceDesc& device, const std::string& key, uint64_t base, uint64_t size,
                     std::string& error)
{
    if((base & 3u) != 0 || base + size < base || base + size > (1ull << 40))
    {
        error = device.name + ": " + key + " is not a valid 32-bit aligned physical range";
        return 0;
    }
    return new (std::nothrow) ZynqRegion(device.name + "/" + key, base, size);
}

/**
 * @brief A GIC interrupt line. irq.priority must allow FreeRTOS API calls from
 *        the handler (up to 30; the tick uses 31 - 1); irq.trigger is "level"
 *        (default) or "edge".
 */
Interrupt* createInterrupt(const DeviceDesc& device, const std::string& line, unsigned number, std::string& error)
{
    uint64_t priority = kDefaultPriority;
    device.number("irq.priority", priority);
    if(priority < configMAX_API_CALL_INTERRUPT_PRIORITY || priority > kLowestPriority)
    {
        error = device.name + ": irq.priority must be " + std::to_string(configMAX_API_CALL_INTERRUPT_PRIORITY) +
                ".." + std::to_string(kLowestPriority) + " (FreeRTOS API calls from the handler)";
        return 0;
    }
    if(number < 32 || number >= XSCUGIC_MAX_NUM_INTR_INPUTS)
    {
        error = device.name + ": interrupt " + std::to_string(number) +
                " is not an SPI (32..191; PL-PS IRQ0[0..7] = 121..128, IRQ1[0..7] = 136..143)";
        return 0;
    }
    const bool edge = device.value("irq.trigger", "level") == "edge";
    return new (std::nothrow) ZynqInterrupt(device.name + (line.empty() ? "" : "." + line), number,
                                            static_cast<unsigned>(priority), edge);
}

/**
 * @brief A cache-line aligned buffer for DMA, flushed so no dirty cache lines
 *        are left over it.
 */
DmaBuffer* allocDmaBuffer(std::size_t size)
{
    if(size == 0)
        return 0;
    const std::size_t rounded = (size + kLine - 1) & ~(kLine - 1);
    uint8_t* raw = static_cast<uint8_t*>(std::malloc(rounded + kLine));
    if(raw == 0)
        return 0;
    uint8_t* aligned = reinterpret_cast<uint8_t*>((reinterpret_cast<uintptr_t>(raw) + kLine - 1) & ~(kLine - 1));
    std::memset(aligned, 0, rounded);
    Xil_DCacheFlushRange(reinterpret_cast<INTPTR>(aligned), rounded);   // no dirty lines left behind
    ZynqDmaBuffer* b = new (std::nothrow) ZynqDmaBuffer(raw, aligned, rounded);
    if(b == 0)
        std::free(raw);
    return b;
}

/** @brief A new Event; null if the semaphore cannot be made. */
Event* createEvent()
{
    ZynqEvent* e = new (std::nothrow) ZynqEvent();
    if(e != 0 && !e->ok())
    {
        delete e;
        return 0;
    }
    return e;
}

bool inInterrupt() { return g_irqDepth != 0; }

/**
 * @brief A PS I2C controller (I2C0 or I2C1), with its reference and bus clock
 *        (\<key>.ref_hz, \<key>.hz; defaults as on the ZCU216 and BZ10V2).
 */
I2cBus* createI2c(const DeviceDesc& device, const std::string& key, unsigned controller, std::string& error)
{
    static ZynqI2c* controllers[2] = { 0, 0 };
    static const UINTPTR bases[2] = { 0xFF020000u, 0xFF030000u };     // PS I2C0, I2C1
    if(controller > 1)
    {
        error = device.name + ": " + key + " = " + std::to_string(controller) + " (the PS has I2C 0 and 1)";
        return 0;
    }
    if(controllers[controller] == 0)
    {
        uint64_t refHz = 99999001u, busHz = 100000u;           // ZCU216/BZ10V2 I2C reference clock
        device.number(key + ".ref_hz", refHz);
        device.number(key + ".hz", busHz);
        controllers[controller] = new ZynqI2c("ps-i2c" + std::to_string(controller), bases[controller],
                                              static_cast<uint32_t>(refHz), static_cast<uint32_t>(busHz));
    }
    return controllers[controller];
}

} // namespace backend
} // namespace hal
} // namespace paras
