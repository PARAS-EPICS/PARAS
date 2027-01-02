// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file Clk104.cpp
 * @brief The CLK104 clock card's chips (Clk104.h has the path from the CPU):
 *        each chip class turns "write these registers / read this one" into SPI
 *        transfers through the SC18IS602 I2C-to-SPI bridge.
 */
#include "Clk104.h"

#include "OSALTask.h"

#include <cstdio>
#include <cstdlib>

namespace paras {
namespace clk104 {

namespace {

/**
 * @brief Wait `us` microseconds (rounded up to whole milliseconds) for a chip
 *        to settle.
 */
void settle(uint32_t us)
{
    if(us != 0)
        pva::osal::sleepMilliseconds((us + 999u) / 1000u);
}

/** @brief `v` as hexadecimal with `width` digits. */
std::string hex(unsigned v, int width)
{
    char t[16];
    std::snprintf(t, sizeof(t), "0x%0*X", width, v);
    return t;
}

} // namespace

/* ---- bus switch --------------------------------------------------------- */
bool BusSwitch::enableChannel(unsigned channel, std::string& error)
{
    uint8_t v = 0;
    if(!bus_->read(address_, &v, 1, error))
    {
        error = "bus switch: " + error;
        return false;
    }
    v = static_cast<uint8_t>(v | (1u << channel));
    if(!bus_->write(address_, &v, 1, error))
    {
        error = "bus switch: " + error;
        return false;
    }
    return true;
}

/* ---- SC18IS602 ---------------------------------------------------------- */
bool Sc18is602::configure(uint8_t config, std::string& error)
{
    const uint8_t tx[2] = { 0xF0, config };
    if(!bus_->write(address_, tx, 2, error))
    {
        error = "SPI bridge: " + error;
        return false;
    }
    settle(settleUs_);
    return true;
}

/**
 * @brief One SPI transfer through the bridge: write the data with the slave
 *        select in the function byte, wait for the bridge, then read back what
 *        the chip sent.
 */
bool Sc18is602::transfer(unsigned ss, const uint8_t* mosi, uint8_t* miso, std::size_t length, std::string& error)
{
    if(ss > 3 || length == 0 || length + 1 > hal::I2cBus::kMaxTransfer)
    {
        error = "SPI bridge: bad transfer";
        return false;
    }
    uint8_t tx[hal::I2cBus::kMaxTransfer];
    tx[0] = static_cast<uint8_t>(1u << ss);             // function ID = slave-select mask
    for(std::size_t i = 0; i < length; ++i)
        tx[i + 1] = mosi[i];
    if(!bus_->write(address_, tx, length + 1, error))
    {
        error = "SPI bridge: " + error;
        return false;
    }
    settle(settleUs_);                                  // the bridge NACKs while it clocks SPI
    if(miso != 0)
    {
        if(!bus_->read(address_, miso, length, error))
        {
            error = "SPI bridge read-back: " + error;
            return false;
        }
        settle(settleUs_);
    }
    return true;
}

/* ---- SDO mux ------------------------------------------------------------ */
/** @brief Make the two mux bits GPIO outputs. */
void SdoMux::init()
{
    if(gpio_ != 0)
        gpio_->write32(4, ~(3u << shift_));             // the two mux bits are outputs
}

/** @brief Route the SDO of chip `input` to the bridge. */
void SdoMux::select(unsigned input)
{
    if(gpio_ != 0)
        gpio_->write32(0, (input & 3u) << shift_);
}

/* ---- SPI chips ---------------------------------------------------------- */
bool SpiChip::writeWord(uint32_t word, std::string& error)
{
    const uint8_t tx[3] = { static_cast<uint8_t>(word >> 16), static_cast<uint8_t>(word >> 8),
                            static_cast<uint8_t>(word) };
    return bridge_->transfer(ss_, tx, 0, 3, error);
}

/**
 * @brief Write every word of a register table, in order.
 *
 * @return false with `error` naming the word that failed
 */
bool SpiChip::writeTable(const uint32_t* words, std::size_t count, std::string& error)
{
    for(std::size_t i = 0; i < count; ++i)
        if(!writeWord(words[i], error))
        {
            error += " (word " + std::to_string(i) + " = " + hex(words[i], 6) + ")";
            return false;
        }
    return true;
}

/**
 * @brief Send a read command and take the 24-bit reply (SDO routed through the
 *        mux).
 */
bool SpiChip::readWord(uint32_t command, uint32_t& reply, std::string& error)
{
    mux_->select(muxInput_);
    const uint8_t tx[3] = { static_cast<uint8_t>(command >> 16), static_cast<uint8_t>(command >> 8),
                            static_cast<uint8_t>(command) };
    uint8_t rx[3] = { 0, 0, 0 };
    if(!bridge_->transfer(ss_, tx, rx, 3, error))
        return false;
    reply = (static_cast<uint32_t>(rx[0]) << 16) | (static_cast<uint32_t>(rx[1]) << 8) | rx[2];
    return true;
}

bool Lmk04828::reset(std::string& error)
{
    return writeWord(0x000080, error) && writeWord(0x000000, error);
}

/** @brief Read LMK04828 register `address` (8 bits). */
bool Lmk04828::readRegister(uint16_t address, uint8_t& value, std::string& error)
{
    uint32_t reply = 0;
    if(!readWord(0x800000u | (static_cast<uint32_t>(address & 0x1FFFu) << 8), reply, error))
        return false;
    value = static_cast<uint8_t>(reply);
    return true;
}

/**
 * @brief The LMK04828 jitter cleaner has two PLLs: PLL1 locks to the reference,
 *        PLL2 multiplies to the clock frequencies.
 *
 * Both must be locked.
 */
bool Lmk04828::lockStatus(bool& pll1, bool& pll2, std::string& error)
{
    uint8_t r182 = 0, r183 = 0;
    if(!readRegister(0x182, r182, error) || !readRegister(0x183, r183, error))
        return false;
    pll1 = (r182 & 0x02u) != 0;                         // RB_PLL1_LD
    pll2 = (r183 & 0x02u) != 0;                         // RB_PLL2_LD
    return true;
}

bool Lmx2594::reset(std::string& error)
{
    return writeWord(0x000002, error) && writeWord(0x000000, error);
}

/** @brief Read LMX2594 register `address` (16 bits). */
bool Lmx2594::readRegister(uint8_t address, uint16_t& value, std::string& error)
{
    uint32_t reply = 0;
    if(!readWord(0x800000u | (static_cast<uint32_t>(address & 0x7Fu) << 16), reply, error))
        return false;
    value = static_cast<uint16_t>(reply);
    return true;
}

bool Lmx2594::locked(bool& isLocked, std::string& error)
{
    uint16_t r110 = 0;
    if(!readRegister(110, r110, error))
        return false;
    isLocked = ((r110 >> 9) & 3u) == 2u;                // rb_LD_VCO: 2 = locked
    return true;
}

/* ---- the card ----------------------------------------------------------- */
/** @brief Not opened yet. */
Board::Board()
    : bus_(0), gpio_(0), switch_(0), switchChannel_(5), bridge_(0), mux_(0), lmk_(0), lmxAdc_(0), lmxDac_(0),
      lmkReadback_(true)
{
}

/** @brief Frees the chip objects. */
Board::~Board()
{
    delete lmk_;
    delete lmxAdc_;
    delete lmxDac_;
    delete mux_;
    delete bridge_;
    delete switch_;
}

/**
 * @brief Open the card from its board-file entry: the GPIO that selects the SPI
 *        data-out mux (first: in sim builds its model is also the card's I2C
 *        side), the I2C bus, the I2C switch ("switch = \<address> \<channel>",
 *        default 0x74 5) and the SC18IS602 I2C-to-SPI bridge ("bridge", default
 *        0x2F).
 */
bool Board::open(const std::string& device, std::string& error)
{
    hal::Board& b = hal::board();
    const hal::DeviceDesc* d = b.device(device);
    if(d == 0)
    {
        error = "no device '" + device + "' in the board file";
        return false;
    }
    /* The GPIO first: in sim builds its model is also the I2C side of the card. */
    if(!d->value("gpio").empty())
    {
        gpio_ = b.region(device, error, "gpio");
        if(gpio_ == 0)
            return false;
    }
    bus_ = b.i2c(device, error);
    if(bus_ == 0)
        return false;

    uint64_t swAddr = 0x74, swChan = 5, bridgeAddr = 0x2F, settleUs = 1000, shift = 0;
    {
        const std::string sw = d->value("switch", "0x74 5");
        char a[32] = { 0 };
        unsigned c = 5;
        if(std::sscanf(sw.c_str(), "%31s %u", a, &c) >= 1)
        {
            swAddr = std::strtoull(a, 0, 0);
            swChan = c;
        }
    }
    d->number("bridge", bridgeAddr);
    d->number("settle_us", settleUs);
    d->number("mux.shift", shift);
    lmkReadback_ = d->value("lmk.readback", "yes") != "no";

    switch_ = new BusSwitch(bus_, static_cast<uint8_t>(swAddr));
    switchChannel_ = static_cast<unsigned>(swChan);
    bridge_ = new Sc18is602(bus_, static_cast<uint8_t>(bridgeAddr), static_cast<uint32_t>(settleUs));
    mux_ = new SdoMux(gpio_, static_cast<unsigned>(shift));
    /* Slave selects and mux inputs as on the bench (SELECT_SPI_SDO = 1 << (3 - chip)). */
    lmxAdc_ = new Lmx2594(bridge_, mux_, 3, LMX_ADC);
    lmxDac_ = new Lmx2594(bridge_, mux_, 2, LMX_DAC);
    lmk_ = new Lmk04828(bridge_, mux_, 1, LMK);
    return true;
}

bool Board::init(std::string& error)
{
    if(!switch_->enableChannel(switchChannel_, error))
        return false;
    mux_->init();
    return bridge_->configure(0x03, error);
}

/**
 * @brief Program a clock plan: the LMK first (it feeds the LMX reference), then
 *        both LMX2594 synthesizers (ADC and DAC tile clocks).
 */
bool Board::program(const uint32_t* lmk, std::size_t lmkCount, const uint32_t* lmxAdc, const uint32_t* lmxDac,
                    std::size_t lmxCount, std::string& error)
{
    if(!lmxAdc_->reset(error) || !lmxDac_->reset(error) || !lmk_->reset(error))
    {
        error = "chip reset: " + error;
        return false;
    }
    if(!lmk_->writeTable(lmk, lmkCount, error))
    {
        error = "LMK04828: " + error;
        return false;
    }
    if(!lmxAdc_->writeTable(lmxAdc, lmxCount, error))
    {
        error = "LMX2594 (ADC): " + error;
        return false;
    }
    if(!lmxDac_->writeTable(lmxDac, lmxCount, error))
    {
        error = "LMX2594 (DAC): " + error;
        return false;
    }
    return true;
}

/**
 * @brief Read the lock state of every PLL (LMK PLL1 and PLL2, both LMX).
 *
 * @return false with `error` when a chip cannot be read
 */
bool Board::lockStatus(Lock& lock, std::string& error)
{
    lock = Lock();
    if(!lmxAdc_->locked(lock.lmxAdc, error) || !lmxDac_->locked(lock.lmxDac, error))
        return false;
    if(lmkReadback_)
        return lmk_->lockStatus(lock.lmkPll1, lock.lmkPll2, error);
    /* No LMK read-back wired: both LMX lock only on the LMK's 250 MHz, which
     * needs PLL2; PLL1 (the reference) cannot be seen. */
    lock.lmkInferred = true;
    lock.lmkPll2 = lock.lmxAdc && lock.lmxDac;
    lock.lmkPll1 = lock.lmkPll2;
    return true;
}

} // namespace clk104
} // namespace paras
