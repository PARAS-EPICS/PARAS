// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file LlrfClock.cpp
 * @brief The "llrf-clock" driver: the state machine of LlrfClock.h that brings
 *        the RFSoC's clocks up (program the CLK104, wait for lock, start the
 *        data converter tiles, multi-tile sync, NCO sync) and then watches the
 *        locks.
 */
#include "LlrfClock.h"

#include "Clk104.h"
#include "Driver.h"
#include "llrf_plans.h"

#include "OSALAtomic.h"
#include "OSALTask.h"
#include "OSALTime.h"
#include "../PVA/PVALog.h"

#if defined(PARAS_HAL_BACKEND_SIM)
#include "Clk104Sim.h"
#include "HalSim.h"
#endif

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <vector>

namespace paras {

namespace {

/**
 * @brief The clock manager's states, from OFF through programming and locking
 *        to READY, or FAULT.
 */
enum State { S_OFF = 0, S_PROGRAM, S_LOCK, S_TILES, S_MTS, S_NCO_SYNC, S_READY, S_FAULT };
const char* const kStateNames[] = { "OFF", "PROGRAM", "LOCK", "TILES", "MTS", "NCO_SYNC", "READY", "FAULT" };

/**
 * @brief Where the clocks come from: the card's own reference, an external
 *        reference (cleaned or distributed), or an external sample clock.
 */
enum Source { SRC_INTERNAL = 0, SRC_EXT_REF_CLEAN, SRC_EXT_REF_DIST, SRC_EXT_SAMPLE_CLK };
const char* const kSourceNames[] = { "INTERNAL", "EXT_REF_CLEAN", "EXT_REF_DIST", "EXT_SAMPLE_CLK" };

/** @brief The LLRF operating mode the clocks are set up for. */
enum Mode { M_OFF = 0, M_OPEN_LOOP, M_CLOSED_LOOP, M_EMULATOR, M_CALIBRATION };

const uint64_t kVcxoHz = 160000000ull;     ///< CLK104 LMK04828 OSCin
const uint64_t kPll1PfdHz = 80000ull;      ///< bench PLL1 phase detector: keep the CLK104 loop filter happy
const uint32_t kPll1Max = 16383;

/**
 * @brief Greatest common divisor: used to check a reference frequency divides
 *        down to the PLL1 phase-detector frequency exactly.
 */
uint64_t gcd64(uint64_t a, uint64_t b)
{
    while(b != 0)
    {
        const uint64_t t = a % b;
        a = b;
        b = t;
    }
    return a;
}

/**
 * @brief PLL1 dividers locking the 160 MHz VCXO to refHz: R1 = ref/pfd, N1 =
 *        vcxo/pfd, pfd = gcd/k closest to 80 kHz (same choice as
 *        tools/llrf-plan).
 */
bool pll1Dividers(uint64_t refHz, uint32_t& r1, uint32_t& n1, std::string& error)
{
    const uint64_t g = gcd64(refHz, kVcxoHz);
    const uint64_t rb = refHz / g, nb = kVcxoHz / g;
    double best = -1;
    for(uint64_t k = 1; rb * k <= kPll1Max && nb * k <= kPll1Max; ++k)
    {
        const double pfd = static_cast<double>(g) / static_cast<double>(k);
        if(pfd > 40e6)
            continue;
        const double d = std::fabs(pfd - static_cast<double>(kPll1PfdHz));
        if(best < 0 || d < best)
        {
            best = d;
            r1 = static_cast<uint32_t>(rb * k);
            n1 = static_cast<uint32_t>(nb * k);
        }
    }
    if(best < 0)
    {
        char t[160];
        std::snprintf(t, sizeof(t), "LMK PLL1 cannot lock the 160 MHz VCXO to %.6f MHz (needs R1 = %llu, max %u)",
                      static_cast<double>(refHz) / 1e6, static_cast<unsigned long long>(rb), kPll1Max);
        error = t;
        return false;
    }
    return true;
}

/**
 * @brief A plan is a list of 24-bit register words (address << 8 | value):
 *        change or read one register inside it.
 */
void setLmk(std::vector<uint32_t>& t, unsigned address, unsigned value)
{
    for(std::size_t i = 0; i < t.size(); ++i)
        if(((t[i] >> 8) & 0x1FFFu) == address)
        {
            t[i] = (address << 8) | (value & 0xFFu);
            return;
        }
}

/**
 * @brief The value of LMK register `address` in a register table (0 if absent).
 */
unsigned getLmk(const std::vector<uint32_t>& t, unsigned address)
{
    for(std::size_t i = 0; i < t.size(); ++i)
        if(((t[i] >> 8) & 0x1FFFu) == address)
            return t[i] & 0xFFu;
    return 0;
}

#if defined(PARAS_HAL_BACKEND_SIM)
/**
 * @brief Tiles run when the CLK104 model delivers the plan's sample clocks; MTS
 *        needs SYSREF.
 *
 * Latencies are fixed numbers of the model.
 */
class RfdcSim : public RfdcControl
{
public:
    /**
     * @brief A simulated RF data converter driven by the simulated CLK104
     *        `card`.
     */
    explicit RfdcSim(clk104::SimCard* card) : card_(card), adc_(0), dac_(0) {}
    /** @brief "sim". */
    const char* name() const override { return "sim"; }
    bool startTiles(double adcMsps, double dacMsps, int adc[4], int dac[4], std::string& error) override
    {
        adc_ = adcMsps;
        dac_ = dacMsps;
        const bool adcOk = std::fabs(card_->lmxOutputMhz(0) - adcMsps) < 1e-6;
        const bool dacOk = std::fabs(card_->lmxOutputMhz(1) - dacMsps) < 1e-6;
        for(int i = 0; i < 4; ++i)
        {
            adc[i] = adcOk ? 15 : 6;        // 6: waiting for the sample clock
            dac[i] = dacOk ? 15 : 6;
        }
        if(!adcOk || !dacOk)
        {
            error = std::string(adcOk ? "" : "ADC") + (adcOk || dacOk ? "" : " and ") + (dacOk ? "" : "DAC") +
                    " tiles: no sample clock at the plan's rate";
            return false;
        }
        return true;
    }
    bool multiTileSync(int target, int& adcLatency, int& dacLatency, std::string& error) override
    {
        if(card_->sysrefMhz() <= 0)
        {
            error = "MTS: no SYSREF";
            return false;
        }
        adcLatency = 64;
        dacLatency = 96;
        if(target >= 0)
        {
            if(target < dacLatency)
            {
                error = "MTS: target latency " + std::to_string(target) + " below the measured " +
                        std::to_string(dacLatency);
                return false;
            }
            adcLatency = dacLatency = target;
        }
        return true;
    }
    bool ncoSync(std::string& error) override
    {
        if(card_->sysrefMhz() <= 0)
        {
            error = "NCO sync: no SYSREF";
            return false;
        }
        return true;
    }
    /** @brief Nothing to stop in the simulation. */
    void shutdown() override {}

private:
    clk104::SimCard* card_;
    double adc_, dac_;
};
#endif

/**
 * @brief Driver "llrf-clock": programs the CLK104 and starts the RF data
 *        converter tiles for a clock plan, then watches the locks (the state
 *        machine OFF, PROGRAM, LOCK, TILES, MTS, NCO_SYNC, READY).
 */
class LlrfClock : public Driver
{
public:
    /**
     * @brief Its parameters (CLK_SOURCE, CLK_PLAN, CLK_APPLY, MODE, locks,
     *        state ...) for device `device`.
     */
    LlrfClock(const std::string& name, const hal::DeviceDesc& device)
        : Driver(name), device_(device), rfdc_(0), wake_(0), task_(0), applyRequested_(0),
          applies_(0), faults_(0)
    {
        P_CLK_SOURCE = addParam("CLK_SOURCE", Int32, true);
        P_CLK_PLAN = addParam("CLK_PLAN", Int32, true);
        P_CLK_APPLY = addParam("CLK_APPLY", Int32, true);
        P_MODE = addParam("MODE", Int32, true);
        P_MTS_TARGET = addParam("MTS_TARGET", Int32, true);
        P_LOCK_TIMEOUT_MS = addParam("LOCK_TIMEOUT_MS", Int32, true);
        P_MONITOR_MS = addParam("MONITOR_MS", Int32, true);
        P_STATE = addParam("STATE", Int32);
        P_STATUS = addParam("STATUS", String);
        P_PLAN_NAME = addParam("PLAN_NAME", String);
        P_PLAN_COUNT = addParam("PLAN_COUNT", Int32);
        P_F_RF = addParam("F_RF_MHZ", Float64);
        P_ADC_MSPS = addParam("ADC_MSPS", Float64);
        P_DAC_MSPS = addParam("DAC_MSPS", Float64);
        P_SYSREF = addParam("SYSREF_MHZ", Float64);
        P_REF_MHZ = addParam("REF_MHZ", Float64);
        P_REF_OK = addParam("REF_OK", Int32);
        P_LMK_LOCK = addParam("LMK_LOCK", Int32);
        P_LMX_ADC_LOCK = addParam("LMX_ADC_LOCK", Int32);
        P_LMX_DAC_LOCK = addParam("LMX_DAC_LOCK", Int32);
        P_LMK_INFERRED = addParam("LMK_LOCK_INFERRED", Int32);
        P_ADC_MTS = addParam("ADC_MTS_LATENCY", Int32);
        P_DAC_MTS = addParam("DAC_MTS_LATENCY", Int32);
        for(int i = 0; i < 4; ++i)
        {
            P_ADC_TILE[i] = addParam("ADC" + std::to_string(i) + "_STATE", Int32);
            P_DAC_TILE[i] = addParam("DAC" + std::to_string(i) + "_STATE", Int32);
        }
        P_LOOP_PHASE = addParam("LOOP_PHASE_OFFSET", Float64);
        P_APPLIES = addParam("APPLIES", Int32);
        P_FAULTS = addParam("FAULTS", Int32);
        P_APPLY_MS = addParam("APPLY_TIME_MS", Float64);
        P_RFDC = addParam("RFDC", String);
    }

    /** @brief Frees the RF data converter backend. */
    ~LlrfClock() override
    {
        delete rfdc_;
    }

    const char* typeName() const override { return "llrf-clock"; }

    /**
     * @brief Open the card, choose the plan from the board file and start the
     *        task.
     *
     * @return false with `error` when the card or the plan is not usable
     */
    bool init(std::string& error)
    {
        const std::string planName = device_.value("plan", "bench");
        int plan = -1;
        for(std::size_t i = 0; i < LLRF_CLOCK_PLAN_COUNT; ++i)
            if(planName == llrf_clock_plans[i].name)
                plan = static_cast<int>(i);
        if(plan < 0)
        {
            error = "plan '" + planName + "' is not in llrf_plans.h (" + planList() + ")";
            plan = 0;
        }
        const std::string src = device_.value("source", "INTERNAL");
        int source = -1;
        for(int i = 0; i < 4; ++i)
            if(src == kSourceNames[i])
                source = i;
        if(source < 0)
        {
            error = "source '" + src + "': INTERNAL or EXT_REF_CLEAN";
            source = SRC_INTERNAL;
        }
        uint64_t v = 0;
        setInt32(P_CLK_PLAN, plan);
        setInt32(P_CLK_SOURCE, source);
        setInt32(P_CLK_APPLY, 0);
        setInt32(P_MODE, M_OFF);
        setInt32(P_MTS_TARGET, device_.value("mts.target").empty() ? -1 : std::atoi(device_.value("mts.target").c_str()));
        setInt32(P_LOCK_TIMEOUT_MS, device_.number("lock_timeout_ms", v) ? static_cast<int32_t>(v) : 1000);
        setInt32(P_MONITOR_MS, device_.number("monitor_ms", v) ? static_cast<int32_t>(v) : 1000);
        setInt32(P_PLAN_COUNT, static_cast<int32_t>(LLRF_CLOCK_PLAN_COUNT));
        setState(S_OFF, "off");
        setInt32(P_APPLIES, 0);
        setInt32(P_FAULTS, 0);
        clearLocks();
        showPlan(plan);
        if(!error.empty())
            return false;

        if(!card_.open(device_.name, error))
            return false;

        const std::string rfdc = device_.value("rfdc",
#if defined(PARAS_HAL_BACKEND_SIM)
                                               "sim"
#else
                                               "none"
#endif
        );
#if defined(PARAS_HAL_BACKEND_SIM)
        if(rfdc == "sim")
        {
            clk104::SimCard* card = dynamic_cast<clk104::SimCard*>(hal::sim::modelOf(device_.name));
            if(card == 0)
            {
                error = "rfdc = sim needs sim.model = clk104 on the device";
                return false;
            }
            rfdc_ = new RfdcSim(card);
        }
#endif
        if(rfdc_ == 0 && rfdc != "none")
        {
            error = "rfdc = " + rfdc + ": not available in this build (sim | none)";
            return false;
        }
        setString(P_RFDC, rfdc_ != 0 ? rfdc_->name() : "none");
        wake_ = hal::createEvent();
        if(wake_ == 0)
        {
            error = "cannot create the wake-up event";
            return false;
        }
        return true;
    }

    bool start(std::string& error) override
    {
        if(wake_ == 0)
            return true;                                // init failed: records show STATUS
        if(device_.value("apply_at_start", "yes") != "no")
            applyRequested_ = 1;
        publish();
        task_ = pva::osal::createTask([this]() { loop(); }, "LlrfClock", 0, pva::osal::kPriorityWorker);
        if(task_ == 0 || !task_->startDetached())
        {
            error = "cannot start the driver task";
            return false;
        }
        if(applyRequested_.load() != 0)
            wake_->signal();
        return true;
    }

    bool writeInt32(int index, int32_t value, std::string& error) override
    {
        if(index == P_CLK_PLAN)
        {
            if(value < 0 || value >= static_cast<int32_t>(LLRF_CLOCK_PLAN_COUNT))
            {
                error = "CLK_PLAN 0.." + std::to_string(LLRF_CLOCK_PLAN_COUNT - 1) + " (" + planList() + ")";
                return false;
            }
            setInt32(index, value);
            showPlan(value);                            // selected; applied by CLK_APPLY
            return true;
        }
        if(index == P_CLK_SOURCE)
        {
            if(value == SRC_EXT_REF_DIST || value == SRC_EXT_SAMPLE_CLK)
            {
                error = std::string(kSourceNames[value]) + " needs the CLK104 rework (not on a stock board)";
                return false;
            }
            if(value != SRC_INTERNAL && value != SRC_EXT_REF_CLEAN)
            {
                error = "CLK_SOURCE: 0 INTERNAL, 1 EXT_REF_CLEAN";
                return false;
            }
        }
        else if(index == P_CLK_APPLY)
        {
            if(value == 0)
            {
                setInt32(index, 0);
                return true;
            }
            if(getInt32(P_MODE) != M_OFF)
            {
                error = "a clock re-plan is allowed only in MODE OFF";
                return false;
            }
            if(wake_ == 0)
            {
                error = "driver not initialized: " + getString(P_STATUS);
                return false;
            }
            setInt32(index, 1);
            setState(S_PROGRAM, "apply requested");   // visible at once: READY now means the new plan
            publish();
            applyRequested_ = 1;
            wake_->signal();
            return true;
        }
        else if(index == P_MODE)
        {
            if(value != M_OFF)
            {
                error = "only MODE OFF (clocks only, DAC muted) exists yet; the LLRF modes need the firmware";
                return false;
            }
        }
        else if((index == P_LOCK_TIMEOUT_MS || index == P_MONITOR_MS) && value < 10)
        {
            error = "must be >= 10 ms";
            return false;
        }
        setInt32(index, value);
        return true;
    }

    std::string report() const override
    {
        std::ostringstream o;
        o << "llrf-clock " << name() << ": " << kStateNames[getInt32(P_STATE)] << ", plan "
          << getString(P_PLAN_NAME) << ", source " << kSourceNames[getInt32(P_CLK_SOURCE)] << ", locks REF "
          << getInt32(P_REF_OK) << " LMK " << getInt32(P_LMK_LOCK) << " LMX " << getInt32(P_LMX_ADC_LOCK) << "/"
          << getInt32(P_LMX_DAC_LOCK) << ", RFDC " << getString(P_RFDC) << ", " << getString(P_STATUS) << "\n";
        return o.str();
    }

private:
    /** @brief The plans as "0 name, 1 name, ...", for error messages. */
    static std::string planList()
    {
        std::string s;
        for(std::size_t i = 0; i < LLRF_CLOCK_PLAN_COUNT; ++i)
            s += (i ? ", " : "") + std::to_string(i) + " " + llrf_clock_plans[i].name;
        return s;
    }

    /** @brief Show plan `plan`'s frequencies in the parameters. */
    void showPlan(int plan)
    {
        const LlrfClockPlan& p = llrf_clock_plans[plan];
        setString(P_PLAN_NAME, p.name);
        setFloat64(P_F_RF, p.f_rf_mhz);
        setFloat64(P_ADC_MSPS, p.adc_msps);
        setFloat64(P_DAC_MSPS, p.dac_msps);
        setFloat64(P_SYSREF, p.sysref_mhz);
    }

    void setState(State s, const std::string& status, int severity = 0)
    {
        setInt32(P_STATE, s);
        setString(P_STATUS, status);
        setAlarm(P_STATE, severity, severity ? "STATE" : "NO_ALARM", severity ? status : std::string());
        setAlarm(P_STATUS, severity, severity ? "STATE" : "NO_ALARM", severity ? status : std::string());
    }

    /** @brief Set every lock parameter to 0. */
    void clearLocks()
    {
        setInt32(P_REF_OK, 0);
        setInt32(P_LMK_LOCK, 0);
        setInt32(P_LMX_ADC_LOCK, 0);
        setInt32(P_LMX_DAC_LOCK, 0);
        setInt32(P_LMK_INFERRED, 0);
        setInt32(P_ADC_MTS, -1);
        setInt32(P_DAC_MTS, -1);
        for(int i = 0; i < 4; ++i)
        {
            setInt32(P_ADC_TILE[i], -1);
            setInt32(P_DAC_TILE[i], -1);
        }
    }

    /**
     * @brief Count a fault, go to FAULT with the reason and stop the tiles.
     */
    void fault(const std::string& why)
    {
        ++faults_;
        setInt32(P_FAULTS, static_cast<int32_t>(faults_));
        setState(S_FAULT, "fault: " + why, 2);
        if(rfdc_ != 0)
            rfdc_->shutdown();                          // RF drive muted
        PVA_LOG(LogLevel::ERROR, "llrf-clock %s: %s", name().c_str(), why.c_str());
        publish();
    }

    /**
     * @brief The plan's LMK table with the PLL1 input set for the clock source.
     */
    bool lmkTable(const LlrfClockPlan& p, int source, std::vector<uint32_t>& t, double& refMhz, std::string& error)
    {
        t.assign(p.lmk, p.lmk + 136);
        uint64_t clkin = 1, refHz = 0;
        if(source == SRC_INTERNAL)
        {
            device_.number("internal_clkin", clkin);
            std::string v = device_.value("internal_ref_mhz", "10");
            refHz = static_cast<uint64_t>(std::llround(std::atof(v.c_str()) * 1e6));
        }
        else
        {
            device_.number("external_clkin", clkin);
            std::string v = device_.value("ext_ref_mhz");
            const double mhz = v.empty() ? p.f_rf_mhz : std::atof(v.c_str());
            if(mhz <= 0)
            {
                error = std::string("plan ") + p.name + " has no RF frequency: give ext_ref_mhz for EXT_REF_CLEAN";
                return false;
            }
            refHz = static_cast<uint64_t>(std::llround(mhz * 1e6));
        }
        if(clkin > 2)
        {
            error = "CLKin must be 0, 1 or 2";
            return false;
        }
        uint32_t r1 = 0, n1 = 0;
        if(!pll1Dividers(refHz, r1, n1, error))
            return false;
        const unsigned rAddr = 0x153 + 2 * static_cast<unsigned>(clkin);   // CLKin0_R / 1_R / 2_R
        setLmk(t, rAddr, (r1 >> 8) & 0x3Fu);
        setLmk(t, rAddr + 1, r1 & 0xFFu);
        setLmk(t, 0x159, (n1 >> 8) & 0x3Fu);                                // PLL1_N
        setLmk(t, 0x15A, n1 & 0xFFu);
        const unsigned sel = getLmk(t, 0x147);                              // CLKin_SEL_MODE = manual clkin
        setLmk(t, 0x147, (sel & ~0x70u) | (static_cast<unsigned>(clkin) << 4));
        refMhz = static_cast<double>(refHz) / 1e6;
        return true;
    }

    /**
     * @brief Program and start everything for the chosen plan and source, step
     *        by step, timing each; any failure goes to FAULT.
     */
    void apply()
    {
        const uint64_t t0 = pva::osal::monotonicMicroseconds();
        const int plan = getInt32(P_CLK_PLAN);
        const int source = getInt32(P_CLK_SOURCE);
        const LlrfClockPlan& p = llrf_clock_plans[plan];
        showPlan(plan);
        clearLocks();
        if(rfdc_ != 0)
            rfdc_->shutdown();
        setState(S_PROGRAM, std::string("programming ") + p.name + " (" + kSourceNames[source] + ")");
        publish();

        std::string error;
        std::vector<uint32_t> lmk;
        double refMhz = 0;
        if(!lmkTable(p, source, lmk, refMhz, error))
            return fault(error);
        setFloat64(P_REF_MHZ, refMhz);
        if(!card_.init(error) || !card_.program(lmk.data(), lmk.size(), p.lmx_adc, p.lmx_dac, 116, error))
            return fault(error);

        setState(S_LOCK, "waiting for lock");
        publish();
        clk104::Board::Lock lock;
        const uint64_t until = pva::osal::monotonicMicroseconds() + 1000ull * getInt32(P_LOCK_TIMEOUT_MS);
        for(;;)
        {
            if(!card_.lockStatus(lock, error))
                return fault("lock read-back: " + error);
            showLocks(lock);
            if(lock.all())
                break;
            if(pva::osal::monotonicMicroseconds() > until)
            {
                publish();
                return fault("no lock within " + std::to_string(getInt32(P_LOCK_TIMEOUT_MS)) + " ms (" +
                             unlocked(lock) + ")");
            }
            pva::osal::sleepMilliseconds(10);
        }

        if(rfdc_ != 0)
        {
            setState(S_TILES, "starting tiles");
            publish();
            int adc[4], dac[4];
            const bool ok = rfdc_->startTiles(p.adc_msps, p.dac_msps, adc, dac, error);
            for(int i = 0; i < 4; ++i)
            {
                setInt32(P_ADC_TILE[i], adc[i]);
                setInt32(P_DAC_TILE[i], dac[i]);
            }
            if(!ok)
                return fault(error);
            setState(S_MTS, "multi-tile sync");
            publish();
            int al = -1, dl = -1;
            if(!rfdc_->multiTileSync(getInt32(P_MTS_TARGET), al, dl, error))
                return fault(error);
            setInt32(P_ADC_MTS, al);
            setInt32(P_DAC_MTS, dl);
            setState(S_NCO_SYNC, "NCO phase reset");
            publish();
            if(!rfdc_->ncoSync(error))
                return fault(error);
        }
        ++applies_;
        setInt32(P_APPLIES, static_cast<int32_t>(applies_));
        setInt32(P_CLK_APPLY, 0);
        setFloat64(P_APPLY_MS, static_cast<double>(pva::osal::monotonicMicroseconds() - t0) / 1000.0);
        setState(S_READY, std::string("ready: ") + p.name + (rfdc_ != 0 ? "" : " (clocks only: no RFDC backend)") +
                              (lock.lmkInferred ? ", LMK lock inferred" : ""));
        publish();
    }

    /**
     * @brief The names of the PLLs that are not locked, for the status text.
     */
    static std::string unlocked(const clk104::Board::Lock& l)
    {
        std::string s;
        if(!l.lmkPll1)
            s += "reference/LMK PLL1 ";
        if(!l.lmkPll2)
            s += "LMK PLL2 ";
        if(!l.lmxAdc)
            s += "LMX ADC ";
        if(!l.lmxDac)
            s += "LMX DAC ";
        if(!s.empty())
            s.erase(s.size() - 1);
        return s + " unlocked";
    }

    /** @brief Show the lock state in the parameters. */
    void showLocks(const clk104::Board::Lock& l)
    {
        setInt32(P_REF_OK, l.lmkPll1 ? 1 : 0);
        setInt32(P_LMK_LOCK, l.lmkPll1 && l.lmkPll2 ? 1 : 0);
        setInt32(P_LMX_ADC_LOCK, l.lmxAdc ? 1 : 0);
        setInt32(P_LMX_DAC_LOCK, l.lmxDac ? 1 : 0);
        setInt32(P_LMK_INFERRED, l.lmkInferred ? 1 : 0);
        const int sev = l.all() ? 0 : 2;
        setAlarm(P_REF_OK, l.lmkPll1 ? 0 : sev, l.lmkPll1 ? "NO_ALARM" : "STATE");
        setAlarm(P_LMK_LOCK, l.lmkPll1 && l.lmkPll2 ? 0 : sev, l.lmkPll1 && l.lmkPll2 ? "NO_ALARM" : "STATE");
        setAlarm(P_LMX_ADC_LOCK, l.lmxAdc ? 0 : sev, l.lmxAdc ? "NO_ALARM" : "STATE");
        setAlarm(P_LMX_DAC_LOCK, l.lmxDac ? 0 : sev, l.lmxDac ? "NO_ALARM" : "STATE");
    }

    /** @brief READY: watch the locks; loss of lock is a fault. */
    void monitor()
    {
        std::string error;
        clk104::Board::Lock lock;
        if(!card_.lockStatus(lock, error))
            return fault("lock read-back: " + error);
        showLocks(lock);
        if(!lock.all())
            return fault("loss of lock (" + unlocked(lock) + "); RF drive muted");
        publish();
    }

    /**
     * @brief The driver task: wait for CLK_APPLY (or, in READY, the monitor
     *        period), then apply or check the locks.
     */
    void loop()
    {
        for(;;)
        {
            const int state = getInt32(P_STATE);
            const uint32_t period = state == S_READY ? static_cast<uint32_t>(getInt32(P_MONITOR_MS)) : 0xFFFFFFFFu;
            wake_->wait(period);
            if(applyRequested_.exchange(0) != 0)
                apply();
            else if(getInt32(P_STATE) == S_READY)
                monitor();
        }
    }

    hal::DeviceDesc device_;
    clk104::Board card_;
    RfdcControl* rfdc_;
    hal::Event* wake_;
    pva::osal::ITask* task_;
    pva::osal::Atomic<int> applyRequested_;
    unsigned long applies_, faults_;

    int P_CLK_SOURCE, P_CLK_PLAN, P_CLK_APPLY, P_MODE, P_MTS_TARGET, P_LOCK_TIMEOUT_MS, P_MONITOR_MS, P_STATE,
        P_STATUS, P_PLAN_NAME, P_PLAN_COUNT, P_F_RF, P_ADC_MSPS, P_DAC_MSPS, P_SYSREF, P_REF_MHZ, P_REF_OK, P_LMK_LOCK,
        P_LMX_ADC_LOCK, P_LMX_DAC_LOCK, P_LMK_INFERRED, P_ADC_MTS, P_DAC_MTS, P_ADC_TILE[4], P_DAC_TILE[4],
        P_LOOP_PHASE, P_APPLIES, P_FAULTS, P_APPLY_MS, P_RFDC;
};

/** @brief Factory of the "llrf-clock" driver type. */
Driver* makeLlrfClock(const std::string& instance, const hal::DeviceDesc& device, std::string& error)
{
    LlrfClock* d = new LlrfClock(instance, device);
    if(!d->init(error))
    {
        d->setString(d->findParam("STATUS"), "error: " + error);
        d->setAlarm(d->findParam("STATUS"), 3, "COMM", error);
        PVA_LOG(LogLevel::ERROR, "llrf-clock %s: %s", instance.c_str(), error.c_str());
        error.clear();
    }
    return d;
}

} // namespace

void registerLlrfClock()
{
    Driver::registerType("llrf-clock", &makeLlrfClock);
}

} // namespace paras
