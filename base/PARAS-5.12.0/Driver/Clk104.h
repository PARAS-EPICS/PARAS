/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_CLK104_H
#define PARAS_CLK104_H
/**
 * @file Clk104.h
 * @brief CLK104 clock card (ZCU216/ZCU208): chip drivers and the board layer.
 *
 * Path from the A53, as in the working bench program:
 *   PS I2C1 -> bus switch (0x74, channel bit 5) -> SC18IS602 I2C-to-SPI
 *   bridge (0x2F) -> SPI to LMX2594 #1 (ADC tiles, SS3), LMX2594 #2 (DAC
 *   tiles, SS2), LMK04828 (SS1). Register read-back comes back on one shared
 *   SDO line chosen by a mux driven from an AXI GPIO in the fabric (so the
 *   bitstream must be loaded before any read-back).
 *
 * Every layer has a test in tests/Clk104Test.cpp against the sim model of
 * the card (Driver/Clk104Sim.cpp).
 */
#include "Hal.h"

#include <stdint.h>
#include <string>
#include <vector>

namespace paras {
namespace clk104 {

/**
 * @brief Bus switch (TCA9548-type): one control byte, a bit per downstream
 *        channel.
 */
class BusSwitch
{
public:
    /** @brief The I2C switch at `address` on `bus`. */
    BusSwitch(hal::I2cBus* bus, uint8_t address) : bus_(bus), address_(address) {}
    /** @brief Read-modify-write: set the channel's bit, keep the others. */
    bool enableChannel(unsigned channel, std::string& error);

private:
    hal::I2cBus* bus_;
    uint8_t address_;
};

/** @brief NXP SC18IS602 I2C-to-SPI bridge. */
class Sc18is602
{
public:
    /**
     * @brief The bridge at `address` on `bus`; `settleUs` is waited after each
     *        transfer.
     */
    Sc18is602(hal::I2cBus* bus, uint8_t address, uint32_t settleUs)
        : bus_(bus), address_(address), settleUs_(settleUs) {}
    /** @brief Function 0xF0: SPI mode/order/clock byte (bench: 0x03). */
    bool configure(uint8_t config, std::string& error);
    /**
     * @brief One SPI transfer on slave-select line ss (0..3): the bytes out,
     *        and what came back on SDO in miso (same length) when miso is not
     *        null.
     */
    bool transfer(unsigned ss, const uint8_t* mosi, uint8_t* miso, std::size_t length, std::string& error);

private:
    hal::I2cBus* bus_;
    uint8_t address_;
    uint32_t settleUs_;
};

/**
 * @brief Which chip's SDO reaches the bridge: the AXI GPIO mux (data register
 *        at 0x0, tri-state at 0x4; bench: tri-state 0xFFFFFFFC = bits 0..1
 *        outputs).
 */
class SdoMux
{
public:
    /** @brief The GPIO register `gpio`, mux bits at `shift`. */
    SdoMux(hal::Region* gpio, unsigned shift) : gpio_(gpio), shift_(shift) {}
    void init();
    void select(unsigned input);

private:
    hal::Region* gpio_;
    unsigned shift_;
};

/** @brief One SPI chip behind the bridge. */
class SpiChip
{
public:
    /** @brief Chip select `ss` of `bridge`, SDO mux input `muxInput`. */
    SpiChip(Sc18is602* bridge, SdoMux* mux, unsigned ss, unsigned muxInput)
        : bridge_(bridge), mux_(mux), ss_(ss), muxInput_(muxInput) {}
    /** @brief A 24-bit word as in the register tables (MSB first). */
    bool writeWord(uint32_t word, std::string& error);
    bool writeTable(const uint32_t* words, std::size_t count, std::string& error);

protected:
    bool readWord(uint32_t command, uint32_t& reply, std::string& error);

private:
    Sc18is602* bridge_;
    SdoMux* mux_;
    unsigned ss_, muxInput_;
};

/**
 * @brief TI LMK04828 jitter cleaner: 24-bit words R/W(1) W1:W0(2) A12..A0(13)
 *        D7..D0(8).
 */
class Lmk04828 : public SpiChip
{
public:
    using SpiChip::SpiChip;
    bool reset(std::string& error);                     ///< 0x000 = 0x80 then 0
    bool readRegister(uint16_t address, uint8_t& value, std::string& error);
    /** @brief Read-back 0x182 / 0x183: PLL1 and PLL2 lock detect. */
    bool lockStatus(bool& pll1, bool& pll2, std::string& error);
};

/**
 * @brief TI LMX2594 synthesizer: 24-bit words R/W(1) A6..A0(7) D15..D0(16).
 */
class Lmx2594 : public SpiChip
{
public:
    using SpiChip::SpiChip;
    bool reset(std::string& error);                     ///< R0 = 2 then 0
    bool readRegister(uint8_t address, uint16_t& value, std::string& error);
    /**
     * @brief R110 rb_LD_VCO == 2: locked (needs MUXOUT_LD_SEL = read-back, R0
     *        bit 2).
     */
    bool locked(bool& locked, std::string& error);
};

/**
 * @brief The whole card, built from the board file:
 *   [clk104]
 *   i2c        = 1                     PS I2C1
 *   gpio       = 0x80080000 0x10000    AXI GPIO of the SDO mux
 *   mux.shift  = 0                     GPIO bit of mux input 0 (bench: bits 0..1)
 *   switch     = 0x74 5                bus switch address, channel
 *   bridge     = 0x2F                  SC18IS602 address
 *   settle_us  = 1000                  wait after each bridge write (bench)
 *   lmk.readback = yes                 LMK lock read over SPI (no: inferred)
 */
class Board
{
public:
    /** @brief The three clock chips of the card. */
    enum Chip { LMX_ADC = 0, LMX_DAC = 1, LMK = 2 };

    Board();
    ~Board();
    bool open(const std::string& device, std::string& error);
    /** @brief Switch, GPIO mux, bridge set-up (bench CLK104_Init). */
    bool init(std::string& error);
    /**
     * @brief Reset all three chips, then load the LMK table and both LMX tables
     *        (bench order).
     */
    bool program(const uint32_t* lmk, std::size_t lmkCount, const uint32_t* lmxAdc, const uint32_t* lmxDac,
                 std::size_t lmxCount, std::string& error);

    /** @brief The lock state of the card's PLLs. */
    struct Lock
    {
        bool lmkPll1, lmkPll2, lmxAdc, lmxDac;
        bool lmkInferred;            ///< lmk.readback = no: PLL2 taken from the LMX locks
        /** @brief True when every PLL is locked. */
        bool all() const { return lmkPll1 && lmkPll2 && lmxAdc && lmxDac; }
    };
    bool lockStatus(Lock& lock, std::string& error);

    /** @brief The LMK04828 clock distributor. */
    Lmk04828& lmk() { return *lmk_; }
    /** @brief The LMX2594 feeding the ADC tiles. */
    Lmx2594& lmxAdc() { return *lmxAdc_; }
    /** @brief The LMX2594 feeding the DAC tiles. */
    Lmx2594& lmxDac() { return *lmxDac_; }

private:
    Board(const Board&);
    Board& operator=(const Board&);

    hal::I2cBus* bus_;
    hal::Region* gpio_;
    BusSwitch* switch_;
    unsigned switchChannel_;
    Sc18is602* bridge_;
    SdoMux* mux_;
    Lmk04828* lmk_;
    Lmx2594 *lmxAdc_, *lmxDac_;
    bool lmkReadback_;
};

} // namespace clk104
} // namespace paras

#endif
