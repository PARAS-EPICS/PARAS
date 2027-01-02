// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file llrfSimDriver.cpp
 * @brief llrfSimDriver: a simulated LLRF board for one cavity, behind the
 *        site's own records (llrf_lehipa_pv.db, llrf_lehipa_float.db converted
 *        from asyn to DTYP "Driver" by asyn2paras.py), to test LlrfControl
 *        without hardware.
 *
 *   llrfSimConfigure(port, fullScale, outputCalDeg, loadedQ)
 *
 * Parameter names are the asyn parameter names of those records (RF_ON,
 * SP_AMP, PH_ROT_IP, PKP_DBM, ...). Plus SRAM_1_WAV..SRAM_6_WAV (the SRAM
 * channels; what each holds follows the SRAM_n selection, as on the board),
 * and the test-only PH_ROT_OP (output rotator), CVTY_QL and SIM_DETUNE.
 *
 * Model (baseband envelope, critically coupled cavity):
 *   dV/dt = (-1/tau + j*dw) V + u/tau        tau = 2 QL / w0, dw = 2 pi detune
 *   pickup seen by the controller  Vm = V * e^(j PH_ROT_IP)
 *   PI feedback  c = P_GAIN e + I_GAIN sum(e),  e = SP - Vm   (FB = Run)
 *   drive        u = (FF + c) * e^(j (PH_ROT_OP - outputCal)),  |u| <= 1
 * Loop phase = PH_ROT_IP + PH_ROT_OP - outputCal: near 0 the loop locks,
 * beyond about +-70 deg it does not.
 */
#include "Driver.h"
#include "Hal.h"
#include "OSALAtomic.h"
#include "OSALTask.h"
#include "ParasIoc.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <random>
#include <string>
#include <vector>

namespace {

typedef std::complex<double> cplx;
const double kPi = 3.14159265358979323846;
const double kCounts = 8192.0;        ///< I/Q counts for amplitude 1.0 (SP 0.18 @ 90 deg -> Q 1474)
const double kAdcFull = 32767.0;      ///< SRAM samples: 16-bit
const int kMaxPoints = 8192;          ///< NELM of the SRAM waveforms

/** @brief The complex value of amplitude `amp` and phase `deg` degrees. */
cplx polar(double amp, double deg) { return std::polar(amp, deg * kPi / 180.0); }
/** @brief The phase of `v` in degrees. */
double deg(cplx v) { return std::arg(v) * 180.0 / kPi; }

/** @brief A driver parameter: name, integer or float, initial value. */
struct ParamDef { const char* name; bool isInt; double value; };

/**
 * @brief Every parameter of the site records, with the CSS panel's values as
 *        defaults.
 */
const ParamDef kParams[] = {
    // bo (Stop = 0 / Run = 1)
    {"RF_ON", true, 0}, {"RF_ON_OP", true, 1}, {"PI_DDS", true, 0}, {"FB", true, 1},
    {"PL_CW", true, 0}, {"PL_SRC", true, 0}, {"ASDT_FB", true, 0}, {"LD_SP", true, 0},
    {"QUIT", true, 0}, {"ACQ_ON", true, 0}, {"MAN_ACQ_ON", true, 0}, {"ACQ_ALL_MEM", true, 0},
    {"READ_ALL_SRAM", true, 0}, {"DDS_TRACKING", true, 0},
    // ao: controls
    {"CM_G_L", false, 0}, {"CM_G_H", false, 0}, {"FF_AMP", false, 0.313}, {"FF_PH", false, 0},
    {"P_GAIN", false, 3.75}, {"I_GAIN", false, 0.04}, {"ASDT_I_GAIN", false, 0}, {"ASDT_P_GAIN", false, 0},
    {"SP_PH", false, 90}, {"SP_AMP", false, 0.18}, {"SP_TB_LEN", true, 1023},
    {"PH_ROT_IP", false, 0}, {"FP_PH_ROT", false, 0}, {"RP_PH_ROT", false, 0},
    {"PK_LP_FL", false, 1000}, {"FP_LP_FL", false, 1000}, {"RP_LP_FL", false, 1000},
    {"PHD_LP_FL", false, 1000}, {"REF_LP_FL", false, 1000}, {"REF_PHA", false, 0},
    {"PL_ON", false, 300}, {"PL_OFF", false, 100000}, {"LCK_THR", false, 2},
    {"LEAKAGE_AMP", false, 0.008}, {"LEAKAGE_PH", false, -133}, {"CVTY_FREQ", false, 352e6},
    // ao the board computes (the records write them at PINI; the board overwrites)
    {"FF_I", false, 0}, {"FF_Q", false, 0}, {"SP_I", false, 0}, {"SP_Q", false, 0},
    {"ERR_I", false, 0}, {"ERR_Q", false, 0}, {"PH_ROT_IP_SIN", false, 0}, {"PH_ROT_IP_COS", false, 1},
    {"PH_ROT_IP_I", false, 0}, {"PH_ROT_IP_Q", false, 0}, {"PH_ROT_IP_PH", false, 0},
    {"FP_LP_FL_I", false, 0}, {"FP_LP_FL_Q", false, 0}, {"PH_ROT_FP_PH", false, 0},
    {"RP_LP_FL_I", false, 0}, {"RP_LP_FL_Q", false, 0}, {"LEAKAGE_I", false, 0}, {"LEAKAGE_Q", false, 0},
    // mbbo (values are the records' RVAL)
    {"CVTY_MODE", true, 0}, {"LSDAC_1", true, 0}, {"LSDAC_2", true, 0}, {"TRIG_TYPE", true, 0},
    {"SRAM_CLK", true, 0}, {"REC_LENGTH", true, 8192},
    {"SRAM_1", true, 0}, {"SRAM_2", true, 0}, {"SRAM_3", true, 0},
    {"SRAM_4", true, 0}, {"SRAM_5", true, 0}, {"SRAM_6", true, 0},
    // mbbi
    {"LOOP_RBV", true, 0}, {"PL_MODE_RBV", true, 0}, {"FAULT_STATUS", true, 1},
    {"AMP_LOCK", true, 0}, {"PHASE_LOCK", true, 0},
    // ai
    {"FREQ_REG_TRACK", false, 0}, {"PHASE_DIFF_U", false, 0}, {"PKUP_PHA_ERR", false, 0},
    {"DECM_PKUP_PHA", false, 0}, {"DECM_FP_PHA", false, 0}, {"DECM_PHA_DIFF", false, 0},
    {"PKUP_PHA", false, 0}, {"FP_PHA", false, 0}, {"PHA_DIFF", false, 0}, {"DETUNE", false, 0},
    {"DECM_DETUNE", false, 0}, {"PKP_AMP", false, 0}, {"PKP_AMP_ERR", false, 0},
    {"PKP_DBM", false, -70}, {"FP_DBM", false, -70}, {"RP_DBM", false, -70},
    {"CH5_DBM", false, -66.3}, {"CH6_DBM", false, -66.3}, {"CH7_DBM", false, 8.1}, {"CH8_DBM", false, -70.8},
    // test only (no site record): output rotator, loaded Q, static detuning
    {"PH_ROT_OP", false, 0}, {"CVTY_QL", false, 17000}, {"SIM_DETUNE", false, 0},
};

/**
 * @brief A simulated LLRF cavity: amplitude and phase loops, pulsed or CW, with
 *        noise, drift and waveforms.
 */
class LlrfSimDriver : public paras::Driver
{
public:
    /**
     * @brief A cavity on port `port` with ADC full scale `fullScale`, output
     *        calibration `outCal` and loaded Q `ql`.
     */
    LlrfSimDriver(const std::string& port, double fullScale, double outCal, double ql)
        : paras::Driver(port), fullScale_(fullScale), outCal_(outCal),
          exiting_(false), task_(nullptr), event_(paras::hal::createEvent()),
          rng_(std::hash<std::string>()(port)), noise_(0.0, 1.0)
    {
        for (const ParamDef& p : kParams) {
            const int i = addParam(p.name, p.isInt ? Int32 : Float64, true);
            if (p.isInt) setInt32(i, static_cast<int32_t>(p.value)); else setFloat64(i, p.value);
            idx_[p.name] = i;
        }
        setFloat64(idx_["PH_ROT_OP"], outCal);
        setFloat64(idx_["CVTY_QL"], ql);
        for (int s = 1; s <= 6; ++s) {
            const std::string n = "SRAM_" + std::to_string(s) + "_WAV";
            idx_[n] = addParam(n, Float64Array);
            setFloat64Array(idx_[n], std::vector<double>(kMaxPoints, 0.0));
        }
    }

    /** @brief Stops the simulation task. */
    ~LlrfSimDriver() override
    {
        exiting_.store(true);
        if (event_) event_->signal();
        if (task_) { task_->join(); delete task_; }
        delete event_;
    }

    const char* typeName() const override { return "llrfSim"; }

    bool start(std::string& error) override
    {
        if (!event_) { error = "cannot create the event"; return false; }
        task_ = pva::osal::createTask([this]() { run(); }, "llrfSim", 0,
                                      pva::osal::kPriorityAcquisition);
        if (!task_ || !task_->start()) { error = "cannot start the simulation task"; return false; }
        return true;
    }

    bool writeFloat64(int index, double value, std::string& error) override
    {
        if ((index == idx_["PL_ON"] || index == idx_["PL_OFF"]) && value < 1) {
            error = "pulse time must be >= 1 us";
            return false;
        }
        if (index == idx_["CVTY_FREQ"] && value < 1e6) { error = "frequency must be >= 1 MHz"; return false; }
        if (index == idx_["CVTY_QL"] && value < 100) { error = "QL must be >= 100"; return false; }
        return paras::Driver::writeFloat64(index, value, error);
    }

    bool writeInt32(int index, int32_t value, std::string& error) override
    {
        if (index == idx_["SP_TB_LEN"] && (value < 1 || value > kMaxPoints)) {
            error = "setpoint table length must be 1..8192";
            return false;
        }
        if (!paras::Driver::writeInt32(index, value, error)) return false;
        if (index == idx_["RF_ON"] || index == idx_["PL_CW"]) event_->signal();   // react at once
        return true;
    }

private:
    /** @brief Float parameter `n`. */
    double f(const char* n) { return getFloat64(idx_[n]); }
    /** @brief Integer parameter `n`. */
    int i32(const char* n) { return getInt32(idx_[n]); }
    /** @brief Set float parameter `n`. */
    void setF(const char* n, double v) { setFloat64(idx_[n], v); }
    /** @brief Set integer parameter `n`. */
    void setI(const char* n, int v) { setInt32(idx_[n], v); }
    /** @brief Gaussian noise of deviation `sigma`. */
    double gauss(double sigma) { return sigma * noise_(rng_); }
    /** @brief `mw` milliwatts in dBm. */
    static double dbm(double mw) { return 10.0 * std::log10(std::max(mw, 1e-12)); }

    /** @brief The simulation task: one update per period until stopped. */
    void run()
    {
        double clock = (std::hash<std::string>()(name()) % 60);   // s: drift phase differs per cavity
        while (!exiting_.load()) {
            const bool cw = i32("PL_CW") != 0;
            double period = i32("PL_SRC") ? 0.1 : (f("PL_ON") + f("PL_OFF")) * 1e-6;
            period = std::min(2.0, std::max(0.05, cw ? 0.1 : period));
            event_->wait(static_cast<uint32_t>(period * 1000.0));
            if (exiting_.load()) break;
            clock += period;
            simulate(cw, clock);
        }
    }

    /** @brief One update: loops, signals and waveforms (pulsed or `cw`). */
    void simulate(bool cw, double clock)
    {
        const int n = std::max(256, std::min(kMaxPoints, i32("REC_LENGTH")));
        const bool rf = i32("RF_ON") != 0;
        const bool out = i32("RF_ON_OP") != 0;
        const bool fb = i32("FB") != 0;
        const double onTime = f("PL_ON");
        const double window = cw ? 400.0 : onTime * 1.2 + 20.0;      // us
        const double dt = window / n;
        const double t0 = cw ? 0.0 : 10.0, t1 = cw ? window : 10.0 + onTime;
        const double w0 = 2 * kPi * f("CVTY_FREQ") * 1e-6;           // rad/us
        const double tau = 2.0 * f("CVTY_QL") / w0;                   // us
        const double detuneHz = f("SIM_DETUNE") + 800.0 * std::sin(2 * kPi * clock / 60.0);
        const cplx pole(-1.0 / tau, 2 * kPi * detuneHz * 1e-6);
        const cplx sp = polar(f("SP_AMP"), f("SP_PH"));
        const cplx ff = polar(f("FF_AMP"), f("FF_PH"));
        const cplx pkRot = polar(1.0, f("PH_ROT_IP"));
        const cplx outRot = polar(1.0, f("PH_ROT_OP") - outCal_);
        const double kp = f("P_GAIN"), ki = f("I_GAIN") * dt / 0.04;  // I gain per 0.04 us sample
        const double ramp = cw ? 0.0 : i32("SP_TB_LEN") * dt;         // setpoint table (us)

        std::vector<cplx> vs(n), us(n);
        cplx v = cw && rf && out ? cwState_ : cplx(0, 0), integ = cw ? cwInteg_ : cplx(0, 0);
        cplx sumVm(0, 0), sumU(0, 0), sumR(0, 0);
        int flat = 0;
        double worstAmp = 0, worstPh = 0;
        const double flatFrom = t0 + 0.75 * (t1 - t0);
        for (int i = 0; i < n; ++i) {
            const double t = i * dt;
            const bool on = rf && t >= t0 && t < t1;
            const cplx vm = v * pkRot;
            cplx u(0, 0);
            if (on && out) {
                const double k = ramp > 0 ? std::min(1.0, (t - t0) / ramp) : 1.0;
                cplx c(0, 0);
                if (fb) {
                    const cplx e = k * sp - vm;
                    c = kp * e + integ;
                    if (std::abs((k * ff + c) * outRot) < 1.0) integ += ki * e;   // no wind-up when saturated
                }
                u = (k * ff + c) * outRot;
                if (std::abs(u) > 1.0) u /= std::abs(u);
            }
            v += dt * (pole * v + u / tau);
            vs[i] = v;
            us[i] = u;
            if (on && t >= flatFrom) {
                const cplx m = v * pkRot;
                sumVm += m; sumU += u; sumR += v - u; ++flat;
                if (std::abs(sp) > 1e-6 && std::abs(m) > 1e-9) {
                    worstAmp = std::max(worstAmp, std::abs(std::abs(m) - std::abs(sp)) / std::abs(sp) * 100);
                    worstPh = std::max(worstPh, std::abs(deg(m / sp)));
                } else {
                    worstAmp = worstPh = 1e9;
                }
            }
        }
        if (cw) { cwState_ = v; cwInteg_ = integ; }

        const cplx vm = flat ? sumVm / double(flat) : cplx(0, 0);
        const cplx ua = flat ? sumU / double(flat) : cplx(0, 0);
        const cplx ra = flat ? sumR / double(flat) : cplx(0, 0);
        auto iq = [&](const char* ni, const char* nq, cplx x, double noise) {
            setF(ni, x.real() * kCounts + gauss(noise));
            setF(nq, x.imag() * kCounts + gauss(noise));
        };
        iq("SP_I", "SP_Q", sp, 0);
        iq("FF_I", "FF_Q", ff, 0);
        iq("PH_ROT_IP_I", "PH_ROT_IP_Q", vm, 2);
        iq("ERR_I", "ERR_Q", flat ? sp - vm : cplx(0, 0), 2);
        const cplx fwd = ua * polar(1.0, f("FP_PH_ROT")), refl = ra * polar(1.0, f("RP_PH_ROT"));
        iq("FP_LP_FL_I", "FP_LP_FL_Q", fwd, 2);
        iq("RP_LP_FL_I", "RP_LP_FL_Q", refl, 2);
        iq("LEAKAGE_I", "LEAKAGE_Q", polar(f("LEAKAGE_AMP"), f("LEAKAGE_PH")), 0);
        setF("PH_ROT_IP_SIN", std::sin(f("PH_ROT_IP") * kPi / 180));
        setF("PH_ROT_IP_COS", std::cos(f("PH_ROT_IP") * kPi / 180));
        const double pkPh = std::abs(vm) > 1e-3 ? deg(vm) : 0.0, fpPh = std::abs(fwd) > 1e-3 ? deg(fwd) : 0.0;
        setF("PH_ROT_IP_PH", pkPh);
        setF("PH_ROT_FP_PH", fpPh);
        setF("PKUP_PHA", pkPh + gauss(0.02));
        setF("DECM_PKUP_PHA", pkPh);
        setF("FP_PHA", fpPh + gauss(0.02));
        setF("DECM_FP_PHA", fpPh);
        double diff = pkPh - fpPh;
        while (diff > 180) diff -= 360;
        while (diff < -180) diff += 360;
        setF("PHA_DIFF", diff);
        setF("DECM_PHA_DIFF", diff);
        setF("PHASE_DIFF_U", diff);
        setF("PKUP_PHA_ERR", flat ? deg(vm / sp) : 0.0);
        setF("PKP_AMP", std::abs(vm));
        setF("PKP_AMP_ERR", flat ? std::abs(vm) - std::abs(sp) : 0.0);
        setF("DETUNE", detuneHz);
        setF("DECM_DETUNE", detuneHz);
        setF("FREQ_REG_TRACK", f("CVTY_FREQ") + detuneHz);
        // Powers at the ADC inputs (dBm): +10 at amplitude 1.0 for the pickup,
        // 70 dB couplers for forward/reflected (fullScale kW at |u| = 1); floor -70.
        const double floor_ = -70.0;
        setF("PKP_DBM", flat ? std::max(floor_, 10 + dbm(std::norm(vm))) + gauss(0.02) : floor_ + gauss(0.3));
        setF("FP_DBM", flat ? std::max(floor_, dbm(fullScale_ * std::norm(ua) * 1e6) - 70) + gauss(0.02) : floor_ + gauss(0.3));
        setF("RP_DBM", flat ? std::max(floor_, dbm(fullScale_ * std::norm(ra) * 1e6) - 70) + gauss(0.05) : floor_ + gauss(0.3));
        setF("CH5_DBM", -66.3 + gauss(0.05));
        setF("CH6_DBM", -66.3 + gauss(0.05));
        setF("CH7_DBM", 8.1 + gauss(0.02));
        setF("CH8_DBM", -70.8 + gauss(0.05));
        // Lock over the whole flat top: amplitude within LCK_THR % of the setpoint,
        // phase within LCK_THR % of 180 deg (2 % -> 3.6 deg).
        const double thr = f("LCK_THR");
        setI("AMP_LOCK", flat > 0 && worstAmp < thr);
        setI("PHASE_LOCK", flat > 0 && worstPh < thr * 1.8);
        setI("LOOP_RBV", fb && rf);
        setI("PL_MODE_RBV", cw);

        // SRAM channels: what each one holds follows its SRAM_n selection (16-bit samples).
        auto amp = [](cplx x) { return std::abs(x) * kAdcFull; };
        auto pha = [](cplx x) { return std::abs(x) > 1e-4 ? deg(x) / 180.0 * kAdcFull : 0.0; };
        for (int s = 1; s <= 6; ++s) {
            const int sel = i32(("SRAM_" + std::to_string(s)).c_str());
            std::vector<double> w(n);
            for (int i = 0; i < n; ++i) {
                const cplx vm_i = vs[i] * pkRot, u_i = us[i], r_i = vs[i] - us[i];
                double y = 0;
                if (sel == 0) {                       // ADCn DATA: the raw IF signal of input n
                    const cplx src = s == 1 ? vm_i : s == 3 ? u_i : s == 5 ? r_i : cplx(0, 0);
                    y = std::abs(src) * kAdcFull * std::sin(2 * kPi * 0.21 * i + std::arg(src));
                } else if (s == 1 && (sel == 1 || sel == 6)) y = amp(vm_i);          // CORDIC PICKUP AMP (FINAL)
                else if (s == 1 && sel == 7) y = pha(vm_i);                          // COR PHA PKP
                else if (s == 2 && (sel == 1 || sel == 6)) y = pha(vm_i);            // CORDIC PICKUP PHA / PKP PHA
                else if (s == 3 && sel == 6) y = amp(u_i);                           // FP1 AMP
                else if (s == 4 && sel == 6) y = pha(u_i);                           // FP1 PH
                else if (s == 5 && sel == 6) y = amp(r_i);                           // RP1 AMP
                else if (s == 6 && sel == 6) y = pha(r_i);                           // RP1 PH
                else if (sel == 2) y = i;                                            // SRAM ADDR
                w[i] = y + gauss(12);
            }
            setFloat64Array(idx_["SRAM_" + std::to_string(s) + "_WAV"], w);
        }
        publish();
    }

    double fullScale_, outCal_;
    pva::osal::Atomic<bool> exiting_;
    pva::osal::ITask* task_;
    paras::hal::Event* event_;
    std::mt19937 rng_;
    std::normal_distribution<double> noise_;
    cplx cwState_, cwInteg_;
    std::map<std::string, int> idx_;
};

/**
 * @brief Create a cavity from its device description (fullscale, outcal, ql).
 */
paras::Driver* make(const std::string& name, const paras::hal::DeviceDesc& d, std::string&)
{
    return new LlrfSimDriver(name, std::atof(d.value("fullscale", "15000").c_str()),
                             std::atof(d.value("outcal", "0").c_str()),
                             std::atof(d.value("ql", "17000").c_str()));
}

} // namespace

namespace llrfsim {

bool registerDriver(paras::Ioc& ioc)
{
    if (!paras::Driver::registerType("llrfSim", &make)) return false;
    return ioc.addStartupCommand("llrfSimConfigure",
        "llrfSimConfigure port fullScaleKW outputCalDeg loadedQ",
        [](const std::vector<std::string>& a) {
            if (a.size() < 2) {
                std::fprintf(stderr, "usage: llrfSimConfigure port fullScaleKW outputCalDeg loadedQ\n");
                return 1;
            }
            paras::hal::DeviceDesc d;
            d.name = a[1];
            d.keys["fullscale"] = a.size() > 2 ? a[2] : "15000";
            d.keys["outcal"] = a.size() > 3 ? a[3] : "0";
            d.keys["ql"] = a.size() > 4 ? a[4] : "17000";
            std::string error;
            if (!paras::Driver::create("llrfSim", a[1], d, error)) {
                std::fprintf(stderr, "llrfSimConfigure: %s\n", error.c_str());
                return 1;
            }
            return 0;
        });
}

} // namespace llrfsim
