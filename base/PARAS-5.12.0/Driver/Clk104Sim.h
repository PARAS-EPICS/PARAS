/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_CLK104_SIM_H
#define PARAS_CLK104_SIM_H
/**
 * @file Clk104Sim.h
 * @brief Sim model of the CLK104 card (sim.model = clk104): the AXI GPIO of the
 *        SDO mux on the device's "gpio" region, and on its I2C bus the bus
 *        switch, the SC18IS602 bridge and, behind it, the LMK04828 and both
 *        LMX2594.
 *
 * Lock is worked out from the registers written, not assumed:
 *   LMK PLL2  locks when 160 MHz / R2 x P x N2 is inside the selected VCO band;
 *   LMK PLL1  locks when the reference on the selected CLKin divided by R1
 *             equals 160 MHz / N1 (so a wrong divider for the RF stays unlocked);
 *   LMX2594   locks at its calibration (R0 with FCAL_EN) when the LMK output it
 *             receives x doubler x MULT / (PRE x R) x N is inside 7.5-15 GHz, and
 *             loses lock when that input changes or goes away.
 * Read-back reaches the bridge only from the chip the GPIO mux selects.
 *
 * Board-file keys: sim.clkin0_mhz, sim.clkin1_mhz (references present; the
 * bench's 10 MHz is CLKin1), sim.vcxo_mhz (160).
 */
#include <string>

namespace paras {

void registerClk104SimModel();

namespace clk104 {

/** @brief For tests: hal::sim::modelOf("\<device>") cast to this. */
class SimCard
{
public:
    /** @brief Deleted with its model. */
    virtual ~SimCard() {}
    /** @brief MHz on CLKin0/1/2; 0 = no signal. */
    virtual void setReference(unsigned clkin, double mhz) = 0;
    /** @brief True when the LMK04828 PLL1 (reference to VCXO) is locked. */
    virtual bool lmkPll1Locked() const = 0;
    /** @brief True when the LMK04828 PLL2 (VCXO to VCO) is locked. */
    virtual bool lmkPll2Locked() const = 0;
    /**
     * @brief LMK output feeding both LMX (DCLKout0 divider), 0 when PLL2 is
     *        unlocked.
     */
    virtual double lmkOutputMhz() const = 0;
    /** @brief The SYSREF frequency in MHz, 0 when PLL2 is unlocked. */
    virtual double sysrefMhz() const = 0;
    /**
     * @brief LMX output in MS/s (VCO / channel divider) when locked, else 0.
     *        chip 0 = ADC, 1 = DAC.
     */
    virtual double lmxOutputMhz(unsigned chip) const = 0;
    /** @brief SPI words written to the clock chips so far. */
    virtual unsigned long spiWords() const = 0;
};

} // namespace clk104
} // namespace paras

#endif
