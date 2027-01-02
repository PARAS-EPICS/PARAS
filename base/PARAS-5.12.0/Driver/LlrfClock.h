/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_LLRF_CLOCK_H
#define PARAS_LLRF_CLOCK_H
/**
 * @file LlrfClock.h
 * @brief LLRF clock manager (design doc "Universal RFSoC LLRF - Clock Plan and
 *        Driver Design (ZCU216)"), PARAS driver type "llrf-clock".
 *
 *   OFF -> PROGRAM -> LOCK -> TILES -> MTS -> NCO_SYNC -> READY, or FAULT
 *
 * PROGRAM loads a verified plan (llrf_plans.h, written by tools/llrf-plan)
 * into the CLK104 for the selected clock source; LOCK waits for the LMK and
 * both LMX; TILES/MTS/NCO_SYNC go through an RfdcControl backend. In READY
 * the locks are watched; loss of lock is a fault (STATE FAULT, MAJOR alarm).
 *
 * Board file (the CLK104 device, see Driver/Clk104.h for the card keys):
 *   driver          = llrf-clock llrf
 *   plan            = rf650          plan at start (default: bench)
 *   source          = EXT_REF_CLEAN  INTERNAL | EXT_REF_CLEAN (default INTERNAL)
 *   apply_at_start  = yes            program the clocks when the IOC starts
 *   internal_ref_mhz = 10            reference used in INTERNAL
 *   internal_clkin  = 1              LMK CLKin of the on-board reference
 *   external_clkin  = 1              LMK CLKin of the external reference
 *   ext_ref_mhz     = 100            EXT_REF_CLEAN with a timing reference
 *                                    instead of the RF (default: the plan's f_RF)
 *   lock_timeout_ms = 1000
 *   monitor_ms      = 1000           lock check period in READY
 *   rfdc            = sim | none     RF tile backend (sim builds: sim)
 *   mts.target      = -1             MTS target latency (-1: measured)
 */
#include <string>

namespace paras {

/** @brief RF data converter control used by the clock manager. */
class RfdcControl
{
public:
    /** @brief Deleted by the clock driver. */
    virtual ~RfdcControl() {}
    /** @brief The backend's name ("sim", ...), for reports. */
    virtual const char* name() const = 0;
    /**
     * @brief Start all ADC and DAC tiles at these sample rates; per-tile state
     *        (RFdc TileState, 15 = running) in adc[]/dac[].
     */
    virtual bool startTiles(double adcMsps, double dacMsps, int adc[4], int dac[4], std::string& error) = 0;
    /** @brief Multi-tile sync with SYSREF; target < 0: measured latency. */
    virtual bool multiTileSync(int target, int& adcLatency, int& dacLatency, std::string& error) = 0;
    /** @brief Reset the NCO phases of all channels on one SYSREF event. */
    virtual bool ncoSync(std::string& error) = 0;
    /**
     * @brief Stop the tiles (after a fault, or when the clocks are
     *        reprogrammed).
     */
    virtual void shutdown() = 0;
};

/** @brief Register the "llrf-clock" driver type (DriverBuiltins.cpp). */
void registerLlrfClock();

} // namespace paras

#endif
