// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file adcDriverTest.cpp
 * @brief adcDriverTest: the adc driver against its sim model (HAL sim backend),
 *        without records or network.
 *
 * `make test` (TARGET=LINUX) runs it.
 *
 * Three devices: interrupt mode, polling mode, and one that never delivers
 * data (timeout alarm). Add a check here for every behaviour you add to
 * the driver, and keep adcSim.cpp in step with the hardware.
 */
#include "adcDriver.h"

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
    "driver = adc t_irq\n"
    "sim.model = adc-sim\n"
    "sim.period-ms = 20\n"
    "\n"
    "[polldev]\n"
    "regs = 0xA0020000 0x10000\n"
    "samples = 32\n"
    "poll-ms = 5\n"
    "driver = adc t_poll\n"
    "sim.model = adc-sim\n"
    "sim.period-ms = 20\n"
    "\n"
    "[slowdev]\n"
    "regs = 0xA0030000 0x10000\n"
    "irq = 124\n"
    "timeout-ms = 100\n"
    "driver = adc t_slow\n"
    "sim.model = adc-sim\n"
    "sim.period-ms = 60000\n";

/** @brief The driver instance `name`. */
adc::Driver* get(const char* name)
{
    return dynamic_cast<adc::Driver*>(paras::Driver::find(name));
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
void acquire(adc::Driver* d, const char* name, std::size_t samples, bool interrupts)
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

} // namespace

int main()
{
    std::string error;
    check(adc::registerDriver(), "registerDriver");
    check(paras::hal::board().loadText(kBoard, "test board", error), "board text: " + error);
    check(paras::loadDefaultBoard(error), "drivers created: " + error);

    adc::Driver* irq = get("t_irq");
    adc::Driver* poll = get("t_poll");
    adc::Driver* slow = get("t_slow");
    check(irq != 0 && poll != 0 && slow != 0, "three adc drivers");
    if(irq == 0 || poll == 0 || slow == 0)
    {
        std::printf("adcDriverTest: FAIL (%d of %d checks)\n", g_failures, g_checks);
        return 1;
    }
    check(paras::Driver::startAll(error), "startAll: " + error);
    check(snap(irq, "ID").i == static_cast<int32_t>(adc::reg::ID_VALUE), "ID read at init");
    check(snap(irq, "STATUS").s == "idle", "STATUS idle after start");

    /* Writes the driver refuses. */
    check(!write(irq, "GAIN", 0, error) && !error.empty(), "GAIN 0 refused");
    check(!write(irq, "GAIN", 65, error), "GAIN 65 refused");

    acquire(irq, "interrupt", 64, true);
    acquire(poll, "polling", 32, false);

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
    std::printf("adcDriverTest: %s (%d checks%s)\n", g_failures == 0 ? "PASS" : "FAIL", g_checks,
                g_failures == 0 ? "" : (", " + std::to_string(g_failures) + " failed").c_str());
    return g_failures == 0 ? 0 : 1;
}
