// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file addaDriverTest.cpp
 * @brief addaDriverTest: the adda driver against its sim model (HAL sim
 *        backend), without records or network.
 *
 * `make test` (TARGET=LINUX) runs it.
 *
 * Three devices: interrupt mode, polling mode, and one that never delivers
 * data (timeout alarm). Add a check here for every behaviour you add to
 * the driver, and keep addaSim.cpp in step with the hardware.
 */
#include "addaDriver.h"

#include "Hal.h"
#include "OSALTask.h"

#include <cstdio>
#include <string>

namespace {

int g_failures = 0;
int g_checks = 0;

/** @brief Count a check; print it when it fails. */
void check(bool ok, const std::string& what)
{
    ++g_checks;
    if(!ok)
    {
        ++g_failures;
        std::printf("FAIL %s\n", what.c_str());
    }
}

/**
 * @brief A board file in a string, as board.hal would hold it: one [section]
 *        per device, with its registers, interrupt and driver instance, and the
 *        sim model that stands in for the hardware.
 *
 * The addresses are only names for the sim backend; nothing is mapped on a PC.
 */
const char* const kBoard =
    "[irqdev]\n"
    "regs = 0xA0010000 0x10000\n"
    "irq = 123\n"
    "samples = 64\n"
    "driver = adda t_irq\n"
    "sim.model = adda-sim\n"
    "sim.period-ms = 20\n"
    "\n"
    "[polldev]\n"
    "regs = 0xA0020000 0x10000\n"
    "samples = 32\n"
    "poll-ms = 5\n"
    "driver = adda t_poll\n"
    "sim.model = adda-sim\n"
    "sim.period-ms = 20\n"
    "\n"
    "[slowdev]\n"
    "regs = 0xA0030000 0x10000\n"
    "irq = 124\n"
    "timeout-ms = 100\n"
    "driver = adda t_slow\n"
    "sim.model = adda-sim\n"
    "sim.period-ms = 60000\n"
    "\n"
    "[loopdev]\n"
    "regs = 0xA0040000 0x10000\n"
    "irq = 125\n"
    "loop-ms = 1\n"
    "driver = adda t_loop\n"
    "sim.model = adda-sim\n"
    "sim.plant-tau-ms = 50\n";

/** @brief The driver instance `name`. */
adda::Driver* get(const char* name)
{
    return dynamic_cast<adda::Driver*>(paras::Driver::find(name));
}

/** @brief A snapshot of parameter `param`. */
paras::Driver::Snapshot snap(paras::Driver* d, const char* param)
{
    paras::Driver::Snapshot s = paras::Driver::Snapshot();
    d->snapshot(d->findParam(param), s);
    return s;
}

/**
 * @brief Write a parameter as a record's put would: find it by name, then
 *        writeInt32().
 */
bool write(paras::Driver* d, const char* param, int32_t value, std::string& error)
{
    return d->writeInt32(d->findParam(param), value, error);
}

/* Acquire for a while; check blocks arrive and look like the model's. */
/**
 * @brief The common checks for one device: start acquiring, wait for blocks,
 *        and check the parameters a record would read.
 */
void acquire(adda::Driver* d, const char* name, std::size_t samples, bool interrupts)
{
    const std::string n(name);
    std::string error;
    check(write(d, "GAIN", 2, error), n + ": GAIN 2 accepted");
    check(write(d, "RUN", 1, error), n + ": RUN 1 accepted");
    check(snap(d, "STATUS").s == "running", n + ": STATUS running");
    pva::osal::sleepMilliseconds(400);                     // ~20 blocks at 20 ms
    const int32_t count = snap(d, "COUNT").i;
    check(count >= 5, n + ": blocks arrive (COUNT " + std::to_string(count) + ")");
    const paras::Driver::Snapshot wave = snap(d, "WAVE");
    check(wave.array.size() == samples, n + ": WAVE has " + std::to_string(samples) + " points");
    double peak = 0;
    for(std::size_t k = 0; k < wave.array.size(); ++k)
        peak = wave.array[k] > peak ? wave.array[k] : peak;
    check(peak > 1500 && peak < 2500, n + ": WAVE amplitude follows GAIN 2 (peak " + std::to_string(peak) + ")");
    check(snap(d, "VALUE").defined, n + ": VALUE set");
    const int32_t irqs = snap(d, "IRQS").i;
    check(interrupts ? irqs >= 5 : irqs == 0, n + ": IRQS " + std::to_string(irqs));
    check(snap(d, "MODE").s == (interrupts ? "interrupt" : "polling"), n + ": MODE");
    check(write(d, "RUN", 0, error), n + ": RUN 0 accepted");
    pva::osal::sleepMilliseconds(100);
    const int32_t stopped = snap(d, "COUNT").i;
    pva::osal::sleepMilliseconds(150);
    check(snap(d, "COUNT").i == stopped, n + ": no blocks after RUN 0");
    check(snap(d, "MISSED").i == 0, n + ": no timeouts");
}

/* The DAC: limits, immediate and ramped moves, and the loopback to the ADC. */
/**
 * @brief The DAC: a setpoint with a rate limit is reached gradually, the
 *        readback follows, DAC_BUSY is set while it moves.
 */
void dac(adda::Driver* d)
{
    std::string error;
    check(!write(d, "DAC", 40000, error) && !error.empty(), "DAC 40000 refused (" + error + ")");
    check(!write(d, "DAC_RATE", -1, error), "DAC_RATE -1 refused");
    check(write(d, "DAC_RATE", 0, error) && write(d, "DAC", 1000, error), "DAC 1000 at once");
    pva::osal::sleepMilliseconds(250);
    check(snap(d, "DAC_RBV").i == 1000 && snap(d, "DAC_BUSY").i == 0, "DAC_RBV 1000, not busy");
    check(write(d, "DAC_RATE", 10000, error) && write(d, "DAC", 3000, error), "DAC 3000 at 10000 counts/s");
    pva::osal::sleepMilliseconds(110);
    const int32_t mid = snap(d, "DAC_RBV").i;
    check(mid > 1000 && mid < 3000 && snap(d, "DAC_BUSY").i == 1, "ramping: DAC_RBV " + std::to_string(mid) + ", busy");
    pva::osal::sleepMilliseconds(350);
    check(snap(d, "DAC_RBV").i == 3000 && snap(d, "DAC_BUSY").i == 0, "ramp done: DAC_RBV 3000, not busy");
    check(write(d, "RUN", 1, error), "loopback: RUN 1 (GAIN 2)");
    pva::osal::sleepMilliseconds(200);
    const double value = snap(d, "VALUE").d;
    check(value > 5700 && value < 6300, "loopback: VALUE " + std::to_string(value) + " = GAIN 2 x DAC 3000");
    check(write(d, "RUN", 0, error), "loopback: RUN 0");
}

/** @brief Write a Float64 parameter as a record would. */
bool writeF(paras::Driver* d, const char* param, double value, std::string& error)
{
    return d->writeFloat64(d->findParam(param), value, error);
}

/* The PI loop against a 50 ms plant: it settles, refuses manual DAC writes
 * while on, and keeps time. */
/**
 * @brief The PI loop against the simulated plant: it must bring PV to SP, and
 *        the DAC may not be written by hand while the loop owns it.
 */
void loop(adda::Driver* d)
{
    std::string error;
    check(!writeF(d, "KP", -1, error), "KP -1 refused");
    check(!writeF(d, "SP", 40000, error), "SP 40000 refused");
    check(writeF(d, "SP", 2000, error) && write(d, "LOOP", 1, error), "SP 2000, LOOP 1");
    check(!write(d, "DAC", 100, error), "DAC refused while LOOP 1 (" + error + ")");
    pva::osal::sleepMilliseconds(800);
    const double pv = snap(d, "PV").d;
    check(pv > 1900 && pv < 2100, "loop settles: PV " + std::to_string(pv));
    const int32_t cycles = snap(d, "CYCLES").i;
    check(cycles >= 600, "loop runs at ~1 kHz: CYCLES " + std::to_string(cycles));
    const double period = snap(d, "PERIOD").d;
    check(period > 900 && period < 1100, "PERIOD " + std::to_string(period) + " us");
    check(write(d, "LOOP", 0, error) && write(d, "DAC", 100, error), "LOOP 0, then DAC accepted");
}

} // namespace

int main()
{
    std::string error;
    check(adda::registerDriver(), "registerDriver");
    check(paras::hal::board().loadText(kBoard, "test board", error), "board text: " + error);
    check(paras::loadDefaultBoard(error), "drivers created: " + error);

    adda::Driver* irq = get("t_irq");
    adda::Driver* poll = get("t_poll");
    adda::Driver* slow = get("t_slow");
    adda::Driver* lp = get("t_loop");
    check(irq != 0 && poll != 0 && slow != 0 && lp != 0, "four adda drivers");
    if(irq == 0 || poll == 0 || slow == 0 || lp == 0)
    {
        std::printf("addaDriverTest: FAIL (%d of %d checks)\n", g_failures, g_checks);
        return 1;
    }
    check(paras::Driver::startAll(error), "startAll: " + error);
    check(snap(irq, "ID").i == static_cast<int32_t>(adda::reg::ID_VALUE), "ID read at init");
    check(snap(irq, "STATUS").s == "idle", "STATUS idle after start");

    /* Writes the driver refuses. */
    check(!write(irq, "GAIN", 0, error) && !error.empty(), "GAIN 0 refused");
    check(!write(irq, "GAIN", 65, error), "GAIN 65 refused");

    acquire(irq, "interrupt", 64, true);
    acquire(poll, "polling", 32, false);
    dac(irq);
    loop(lp);

    /* RUN with no data: timeout alarm after timeout-ms, MISSED counts it. */
    check(write(slow, "RUN", 1, error), "slow: RUN 1");
    pva::osal::sleepMilliseconds(400);
    const paras::Driver::Snapshot status = snap(slow, "STATUS");
    check(status.s == "error: no data" && status.severity == 2, "slow: STATUS timeout alarm (" + status.s + ")");
    check(snap(slow, "MISSED").i == 1, "slow: MISSED 1");
    check(write(slow, "RUN", 0, error), "slow: RUN 0");
    check(snap(slow, "STATUS").severity == 0, "slow: RUN 0 clears the alarm");

    irq->stop();
    poll->stop();
    slow->stop();
    lp->stop();
    std::printf("addaDriverTest: %s (%d checks%s)\n", g_failures == 0 ? "PASS" : "FAIL", g_checks,
                g_failures == 0 ? "" : (", " + std::to_string(g_failures) + " failed").c_str());
    return g_failures == 0 ? 0 : 1;
}
