// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file Clk104Sim.cpp
 * @brief Simulation model of the CLK104 clock card ("clk104" in a board file),
 *        so the Clk104 driver runs without hardware.
 *
 * Like the card, it sits behind an I2C switch (0x74, channel 5) and an
 * I2C-to-SPI bridge (0x2F); SPI slave selects reach the LMK04828 jitter cleaner
 * and the two LMX2594 synthesizers (ADC and DAC clocks). The model keeps their
 * registers and computes what the card would do: LMK PLL1 lock (input CLKin
 * selected), PLL2 lock (VCO in range), output and SYSREF frequencies, LMX
 * output after calibration. Shown by the shell's HAL report.
 */
#include "Clk104Sim.h"

#include "HalSim.h"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <vector>

namespace paras {

namespace hal { namespace sim {} }
namespace sim = hal::sim;

namespace {

const uint8_t kSwitch = 0x74;
const uint8_t kBridge = 0x2F;
const unsigned kSwitchChannel = 5;

/** @brief True when `a` equals `b` within floating-point rounding. */
bool same(double a, double b) { return std::fabs(a - b) <= 1e-9 * std::fabs(b) + 1e-12; }

/**
 * @brief Model of the LMK04828: its registers, and its PLLs computed from them.
 */
class Lmk
{
public:
    /** @brief All registers 0. */
    Lmk() : regs_(0x2000, 0) {}
    /** @brief All registers to 0. */
    void reset() { std::fill(regs_.begin(), regs_.end(), 0); }
    /** @brief Register `a` (13-bit address). */
    uint8_t& r(unsigned a) { return regs_[a & 0x1FFFu]; }
    /** @brief Register `a`, read-only. */
    uint8_t r(unsigned a) const { return regs_[a & 0x1FFFu]; }

    /**
     * @brief The PLL2 VCO frequency from the VCXO and the divider registers.
     */
    double vco(double vcxo) const
    {
        const unsigned r2 = ((r(0x160) & 0xFu) << 8) | r(0x161);
        unsigned p = (r(0x162) >> 5) & 7u;
        if(p == 0)
            p = 8;
        const unsigned n2 = ((r(0x166) & 3u) << 16) | (r(0x167) << 8) | r(0x168);
        const bool doubler = (r(0x162) & 1u) != 0;
        if(r2 == 0 || n2 == 0)
            return 0;
        return vcxo * (doubler ? 2 : 1) / r2 * p * n2;
    }
    /** @brief True when the VCO is inside the selected VCO's range. */
    bool pll2(double vcxo) const
    {
        const double f = vco(vcxo);
        const unsigned mux = (r(0x138) >> 5) & 3u;     // 0 VCO0, 1 VCO1
        return mux == 1 ? (f >= 2920 && f <= 3080) : mux == 0 ? (f >= 2370 && f <= 2630) : false;
    }
    /**
     * @brief True when the selected CLKin, divided, matches the VCXO's phase
     *        detector.
     */
    bool pll1(double vcxo, const double clkin[3]) const
    {
        const unsigned sel = (r(0x147) >> 4) & 7u;     // CLKin_SEL_MODE: 0/1/2 = CLKin0/1/2 manual
        if(sel > 2 || clkin[sel] <= 0)
            return false;
        const unsigned rAddr = 0x153 + 2 * sel;
        const unsigned r1 = ((r(rAddr) & 0x3Fu) << 8) | r(rAddr + 1);
        const unsigned n1 = ((r(0x159) & 0x3Fu) << 8) | r(0x15A);
        if(r1 == 0 || n1 == 0)
            return false;
        return same(clkin[sel] / r1, vcxo / n1);
    }
    /**
     * @brief The DCLKout0 frequency (to the LMX references), 0 when PLL2 is
     *        unlocked.
     */
    double output(double vcxo) const                   // DCLKout0 (to the LMX references)
    {
        if(!pll2(vcxo))
            return 0;
        unsigned d = r(0x100) & 0x1Fu;
        if(d == 0)
            d = 32;
        return vco(vcxo) / d;
    }
    /** @brief The SYSREF frequency, 0 when PLL2 is unlocked. */
    double sysref(double vcxo) const
    {
        const unsigned d = ((r(0x13A) & 0x1Fu) << 8) | r(0x13B);
        return pll2(vcxo) && d != 0 ? vco(vcxo) / d : 0;
    }

private:
    std::vector<uint8_t> regs_;
};

/**
 * @brief Model of an LMX2594: its registers, and lock after a calibration at
 *        the current reference.
 */
class Lmx
{
public:
    /** @brief All registers 0, not calibrated. */
    Lmx() : regs_(128, 0), calRef_(0), calVco_(0), calibrated_(false) {}
    /** @brief All registers to 0, not calibrated. */
    void reset()
    {
        std::fill(regs_.begin(), regs_.end(), 0);
        calibrated_ = false;
    }
    /** @brief Register `a` (7-bit address). */
    uint16_t& r(unsigned a) { return regs_[a & 0x7Fu]; }
    /** @brief Register `a`, read-only. */
    uint16_t r(unsigned a) const { return regs_[a & 0x7Fu]; }

    /**
     * @brief The VCO frequency for reference `ref` from the R, pre-R,
     *        multiplier, doubler and N registers.
     */
    double vcoFor(double ref) const
    {
        const unsigned R = (r(11) >> 4) & 0xFFu, pre = r(12) & 0xFFFu, mult = (r(10) >> 7) & 0x1Fu;
        const bool x2 = (r(9) >> 12) & 1u;
        const unsigned n = ((r(34) & 7u) << 16) | r(36);
        if(R == 0 || pre == 0 || mult == 0 || n == 0 || ref <= 0)
            return 0;
        return ref * (x2 ? 2 : 1) * mult / (pre * R) * n;
    }
    /** @brief A calibration (R0 FCAL) at reference `ref`. */
    void calibrate(double ref)
    {
        calRef_ = ref;
        calVco_ = vcoFor(ref);
        calibrated_ = true;
    }
    /**
     * @brief True when calibrated at this reference and the VCO is in range
     *        (7.5 to 15 GHz).
     */
    bool locked(double ref) const
    {
        return calibrated_ && ref > 0 && same(ref, calRef_) && calVco_ >= 7500 && calVco_ <= 15000;
    }
    /**
     * @brief The output frequency (VCO / channel divider) when locked, else 0.
     */
    double output(double ref) const
    {
        static const unsigned div[] = { 2, 4, 6, 8, 12, 16, 24, 32, 48, 64, 72, 96, 128, 192, 256, 384, 512, 768 };
        const unsigned code = (r(75) >> 6) & 0x1Fu;
        if(!locked(ref) || code >= sizeof(div) / sizeof(div[0]))
            return 0;
        return calVco_ / div[code];
    }

private:
    std::vector<uint16_t> regs_;
    double calRef_, calVco_;
    bool calibrated_;
};

/**
 * @brief Model of the CLK104 card: the GPIO mux, the I2C switch and SPI bridge,
 *        and the three clock chips, with injectable references.
 */
class Card : public sim::Model, public sim::I2cModel, public clk104::SimCard
{
public:
    /** @brief A card for device `d`; sim.clkinN_mhz sets the references. */
    explicit Card(const hal::DeviceDesc& d)
        : gpioData_(0), gpioTri_(0xFFFFFFFFu), switch_(0), bridgeConfig_(0), shift_(0), vcxo_(160), spiWords_(0)
    {
        for(unsigned i = 0; i < 3; ++i)
        {
            clkin_[i] = 0;
            std::string v = d.value("sim.clkin" + std::to_string(i) + "_mhz");
            if(!v.empty())
                clkin_[i] = std::atof(v.c_str());
        }
        if(d.value("sim.clkin0_mhz").empty() && d.value("sim.clkin1_mhz").empty())
            clkin_[1] = 10;                             // the CLK104 10 MHz, as on the bench
        if(!d.value("sim.vcxo_mhz").empty())
            vcxo_ = std::atof(d.value("sim.vcxo_mhz").c_str());
        uint64_t shift = 0;
        d.number("mux.shift", shift);
        shift_ = static_cast<unsigned>(shift);
    }

    /** @brief AXI GPIO */
    uint32_t read32(uint32_t offset) override { return offset == 0 ? gpioData_ : offset == 4 ? gpioTri_ : 0; }
    /** @brief A GPIO register write (mux data and tri-state). */
    void write32(uint32_t offset, uint32_t value) override
    {
        if(offset == 0)
            gpioData_ = value;
        else if(offset == 4)
            gpioTri_ = value;
    }

    /** @brief I2C */
    bool i2cWrite(uint8_t address, const uint8_t* data, std::size_t length) override
    {
        if(address == kSwitch)
        {
            switch_ = data[length - 1];
            return true;
        }
        if(address != kBridge || (switch_ & (1u << kSwitchChannel)) == 0)
            return false;                               // the bridge is behind the switch
        const uint8_t fid = data[0];
        if(fid == 0xF0 && length == 2)
        {
            bridgeConfig_ = data[1];
            return true;
        }
        if(fid >= 1 && fid <= 0x0F && length >= 2)
        {
            spi(fid, data + 1, length - 1);
            return true;
        }
        return true;                                    // other functions: accepted, no effect
    }
    /**
     * @brief An I2C read: the switch's channel register, or the bridge's SPI
     *        reply.
     */
    bool i2cRead(uint8_t address, uint8_t* data, std::size_t length) override
    {
        if(address == kSwitch)
        {
            std::memset(data, switch_, length);
            return true;
        }
        if(address != kBridge || (switch_ & (1u << kSwitchChannel)) == 0)
            return false;
        for(std::size_t i = 0; i < length; ++i)
            data[i] = i < miso_.size() ? miso_[i] : 0xFF;
        return true;
    }

    /** @brief The card's clocks, for the board report. */
    std::string report() const override
    {
        std::ostringstream o;
        o << "  sim clk104: CLKin " << clkin_[0] << "/" << clkin_[1] << "/" << clkin_[2] << " MHz, LMK PLL1 "
          << (lmkPll1Locked() ? "locked" : "unlocked") << ", PLL2 " << (lmkPll2Locked() ? "locked" : "unlocked")
          << ", out " << lmkOutputMhz() << " MHz, SYSREF " << sysrefMhz() << " MHz, LMX ADC " << lmxOutputMhz(0)
          << " / DAC " << lmxOutputMhz(1) << " MS/s, " << spiWords_ << " SPI words\n";
        return o.str();
    }

    /** @brief SimCard (tests) */
    void setReference(unsigned clkin, double mhz) override
    {
        if(clkin < 3)
            clkin_[clkin] = mhz;
    }
    /** @brief LMK PLL1 lock, from the model. */
    bool lmkPll1Locked() const override { return lmk_.pll1(vcxo_, clkin_); }
    /** @brief LMK PLL2 lock, from the model. */
    bool lmkPll2Locked() const override { return lmk_.pll2(vcxo_); }
    double lmkOutputMhz() const override { return lmk_.output(vcxo_); }
    /** @brief SYSREF frequency, from the model. */
    double sysrefMhz() const override { return lmk_.sysref(vcxo_); }
    double lmxOutputMhz(unsigned chip) const override { return chip < 2 ? lmx_[chip].output(lmk_.output(vcxo_)) : 0; }
    /** @brief SPI words written so far. */
    unsigned long spiWords() const override { return spiWords_; }

private:
    /**
     * @brief One SPI transfer; slave selects as on the CLK104: SS3 LMX ADC, SS2
     *        LMX DAC, SS1 LMK.
     */
    void spi(uint8_t ss, const uint8_t* b, std::size_t n)
    {
        miso_.assign(n, 0xFF);
        if(n != 3)
            return;
        ++spiWords_;
        const uint32_t w = (static_cast<uint32_t>(b[0]) << 16) | (static_cast<uint32_t>(b[1]) << 8) | b[2];
        const bool rd = (w >> 23) & 1u;
        int chip = ss == 0x08 ? 0 : ss == 0x04 ? 1 : ss == 0x02 ? 2 : -1;
        uint32_t reply = 0xFFFFFF;
        if(chip == 2)
        {
            const unsigned a = (w >> 8) & 0x1FFFu;
            if(rd)
            {
                uint8_t v = lmk_.r(a);
                if(a == 0x182)
                    v = static_cast<uint8_t>(lmkPll1Locked() ? 0x02 : 0x04);
                else if(a == 0x183)
                    v = static_cast<uint8_t>(lmkPll2Locked() ? 0x02 : 0x04);
                reply = v;
            }
            else if(a == 0x000 && (w & 0x80u))
                lmk_.reset();
            else
                lmk_.r(a) = static_cast<uint8_t>(w);
        }
        else if(chip == 0 || chip == 1)
        {
            Lmx& x = lmx_[chip];
            const unsigned a = (w >> 16) & 0x7Fu;
            if(rd)
                reply = a == 110 ? (x.locked(lmk_.output(vcxo_)) ? (2u << 9) : 0u) : x.r(a);
            else if(a == 0 && (w & 2u))
                x.reset();
            else
            {
                x.r(a) = static_cast<uint16_t>(w);
                if(a == 0 && (w & 8u))                  // FCAL_EN: calibrate on the LMK output now
                    x.calibrate(lmk_.output(vcxo_));
            }
        }
        /* SDO reaches the bridge only from the chip the GPIO mux selects. */
        const unsigned sel = (gpioData_ >> shift_) & 3u;
        if(rd && chip >= 0 && static_cast<unsigned>(chip) == sel)
        {
            miso_[0] = static_cast<uint8_t>(reply >> 16);
            miso_[1] = static_cast<uint8_t>(reply >> 8);
            miso_[2] = static_cast<uint8_t>(reply);
        }
    }

    uint32_t gpioData_, gpioTri_;
    uint8_t switch_, bridgeConfig_;
    unsigned shift_;
    double vcxo_;
    double clkin_[3];
    Lmk lmk_;
    Lmx lmx_[2];
    std::vector<uint8_t> miso_;
    unsigned long spiWords_;
};

/** @brief Factory of the "clk104" model. */
sim::Model* makeCard(const hal::DeviceDesc& device, std::string& error)
{
    (void)error;
    return new Card(device);
}

} // namespace

/**
 * @brief Make the "clk104" model available to board files (sim.model = clk104).
 */
void registerClk104SimModel()
{
    sim::registerModel("clk104", &makeCard);
}

} // namespace paras
