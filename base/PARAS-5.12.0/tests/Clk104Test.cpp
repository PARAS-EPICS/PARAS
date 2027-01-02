// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file Clk104Test.cpp
 * @brief CLK104 chip drivers, card layer and the llrf-clock driver against the
 *        sim model of the card (make test-clk104).
 *
 * The board runs the same code; only the HAL backend (PS I2C, AXI GPIO)
 * differs.
 */
#include "Hal.h"
#include "HalSim.h"
#include "Driver.h"
#include "Clk104.h"
#include "Clk104Sim.h"
#include "llrf_plans.h"
#include "OSALTask.h"
#include "OSALTime.h"

#include <cmath>
#include <cstdio>
#include <string>

namespace paras { void registerBuiltinDrivers(); }

using namespace paras;

static int g_failures = 0;
#define CHECK(cond) do { if(!(cond)) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); ++g_failures; } } while(0)

static const char* kBoard =
    "[card]\n"
    "i2c = 1\n"
    "gpio = 0x80080000 0x10000\n"
    "settle_us = 0\n"
    "sim.model = clk104\n"
    "[clk104]\n"
    "i2c = 1\n"
    "gpio = 0x80090000 0x10000\n"
    "settle_us = 0\n"
    "sim.model = clk104\n"
    "sim.clkin1_mhz = 10\n"
    "plan = bench\n"
    "source = INTERNAL\n"
    "monitor_ms = 20\n"
    "driver = llrf-clock llrf\n";

/** @brief The clock plan `name`, or null. */
static const LlrfClockPlan* plan(const char* name)
{
    for(std::size_t i = 0; i < LLRF_CLOCK_PLAN_COUNT; ++i)
        if(std::string(llrf_clock_plans[i].name) == name)
            return &llrf_clock_plans[i];
    return 0;
}

/** @brief The index of plan `name`, or -1. */
static int planIndex(const char* name)
{
    for(std::size_t i = 0; i < LLRF_CLOCK_PLAN_COUNT; ++i)
        if(std::string(llrf_clock_plans[i].name) == name)
            return static_cast<int>(i);
    return -1;
}

/** @brief True when `a` and `b` are equal within rounding. */
static bool near(double a, double b) { return std::fabs(a - b) < 1e-6; }

static bool waitState(Driver* d, int state, uint32_t timeoutMs = 5000)
{
    const int p = d->findParam("STATE");
    const uint64_t until = pva::osal::monotonicMilliseconds() + timeoutMs;
    while(pva::osal::monotonicMilliseconds() < until)
    {
        if(d->getInt32(p) == state)
            return true;
        pva::osal::sleepMilliseconds(2);
    }
    return false;
}

/** @brief Checks: card. */
static void testCard()
{
    std::string e;
    clk104::Board card;
    CHECK(card.open("card", e));
    clk104::SimCard* sim = dynamic_cast<clk104::SimCard*>(hal::sim::modelOf("card"));
    CHECK(sim != 0);
    if(sim == 0)
        return;

    /* Before init the bridge is behind the closed switch: no ACK. */
    CHECK(!card.lmxAdc().writeWord(0x000002, e) && e.find("no ACK from 0x2F") != std::string::npos);
    CHECK(card.init(e));

    /* The bench tables: everything locks, at the bench frequencies. */
    const LlrfClockPlan* b = plan("bench");
    CHECK(b != 0);
    CHECK(card.program(b->lmk, 136, b->lmx_adc, b->lmx_dac, 116, e));
    clk104::Board::Lock lock;
    CHECK(card.lockStatus(lock, e));
    CHECK(lock.all() && !lock.lmkInferred);
    CHECK(near(sim->lmkOutputMhz(), 250));
    CHECK(near(sim->sysrefMhz(), 10));
    CHECK(near(sim->lmxOutputMhz(0), 2000));
    CHECK(near(sim->lmxOutputMhz(1), 6400));
    CHECK(sim->spiWords() >= 136 + 2 * 116);

    /* Read-back goes through the right mux input. */
    uint16_t n = 0;
    CHECK(card.lmxAdc().readRegister(36, n, e) && n == 320);
    CHECK(card.lmxDac().readRegister(36, n, e) && n == 512);
    uint8_t r = 0;
    CHECK(card.lmk().readRegister(0x13B, r, e) && r == 0x2C);       // SYSREF_DIV low byte (300)

    /* rf650 with the RF on CLKin1: locks; outputs and SYSREF from the plan. */
    const LlrfClockPlan* p = plan("rf650");
    CHECK(p != 0);
    sim->setReference(1, 650);
    CHECK(card.program(p->lmk, 136, p->lmx_adc, p->lmx_dac, 116, e));
    CHECK(card.lockStatus(lock, e) && lock.all());
    CHECK(near(sim->lmxOutputMhz(0), 2275) && near(sim->lmxOutputMhz(1), 6500));
    CHECK(std::fabs(sim->sysrefMhz() - 3000.0 / 360) < 1e-9);

    /* A reference that does not match the dividers: PLL1 unlocked, LMX still
     * locked (PLL2 runs from the VCXO). */
    sim->setReference(1, 649);
    CHECK(card.lockStatus(lock, e) && !lock.lmkPll1 && lock.lmkPll2 && lock.lmxAdc && lock.lmxDac);
    sim->setReference(1, 650);
    CHECK(card.lockStatus(lock, e) && lock.all());
}

static void put(Driver* d, const char* name, int32_t v, bool ok = true)
{
    std::string e;
    const bool r = d->writeInt32(d->findParam(name), v, e);
    if(r != ok)
        std::printf("  %s = %d: %s\n", name, v, e.c_str());
    CHECK(r == ok);
}

/** @brief Checks: driver. */
static void testDriver()
{
    std::string e;
    CHECK(Driver::createFromBoard(e));
    Driver* d = Driver::find("llrf");
    CHECK(d != 0);
    if(d == 0)
        return;
    clk104::SimCard* sim = dynamic_cast<clk104::SimCard*>(hal::sim::modelOf("clk104"));
    CHECK(sim != 0);
    CHECK(Driver::startAll(e));

    /* apply_at_start: bench plan, INTERNAL, 10 MHz on CLKin1 -> READY with tiles. */
    CHECK(waitState(d, 6));
    CHECK(d->getString(d->findParam("PLAN_NAME")) == "bench");
    CHECK(d->getInt32(d->findParam("REF_OK")) == 1 && d->getInt32(d->findParam("LMK_LOCK")) == 1);
    CHECK(d->getInt32(d->findParam("LMX_ADC_LOCK")) == 1 && d->getInt32(d->findParam("LMX_DAC_LOCK")) == 1);
    CHECK(d->getInt32(d->findParam("ADC0_STATE")) == 15 && d->getInt32(d->findParam("DAC3_STATE")) == 15);
    CHECK(d->getInt32(d->findParam("ADC_MTS_LATENCY")) == 64 && d->getInt32(d->findParam("DAC_MTS_LATENCY")) == 96);
    CHECK(d->getString(d->findParam("RFDC")) == "sim");
    CHECK(d->getInt32(d->findParam("APPLIES")) == 1);

    /* Rules of the design doc. */
    put(d, "MODE", 1, false);                       // only OFF exists yet
    put(d, "CLK_SOURCE", 2, false);                 // EXT_REF_DIST needs the rework
    put(d, "CLK_PLAN", 99, false);

    /* Re-plan at runtime (in MODE OFF): 325 MHz plan locked to the RF. */
    sim->setReference(1, 325);
    put(d, "CLK_SOURCE", 1);
    put(d, "CLK_PLAN", planIndex("rf325"));
    put(d, "CLK_APPLY", 1);
    CHECK(waitState(d, 6) && d->getInt32(d->findParam("APPLIES")) == 2);
    CHECK(d->getString(d->findParam("PLAN_NAME")) == "rf325");
    CHECK(near(d->getFloat64(d->findParam("REF_MHZ")), 325));
    CHECK(near(sim->lmxOutputMhz(0), 2275) && near(sim->lmxOutputMhz(1), 6500));
    CHECK(sim->lmkPll1Locked());

    /* Loss of the reference while READY: fault, MAJOR alarm, tiles shut down. */
    sim->setReference(1, 0);
    CHECK(waitState(d, 7, 2000));
    CHECK(d->getInt32(d->findParam("FAULTS")) == 1 && d->getInt32(d->findParam("REF_OK")) == 0);
    Driver::Snapshot snap;
    CHECK(d->snapshot(d->findParam("STATE"), snap) && snap.severity == 2);
    CHECK(d->getString(d->findParam("STATUS")).find("loss of lock") != std::string::npos);

    /* Reference back, apply again: READY, alarm cleared. */
    sim->setReference(1, 325);
    put(d, "CLK_APPLY", 1);
    CHECK(waitState(d, 6));
    CHECK(d->snapshot(d->findParam("STATE"), snap) && snap.severity == 0);

    /* Wrong reference for the plan: no lock -> FAULT naming the reference. */
    put(d, "LOCK_TIMEOUT_MS", 50);
    put(d, "CLK_PLAN", planIndex("rf150"));         // dividers for 150 MHz, 325 MHz present
    put(d, "CLK_APPLY", 1);
    CHECK(waitState(d, 7, 2000));
    CHECK(d->getString(d->findParam("STATUS")).find("reference/LMK PLL1") != std::string::npos);

    /* The bench plan has no RF: EXT_REF_CLEAN needs ext_ref_mhz. */
    put(d, "CLK_PLAN", planIndex("bench"));
    put(d, "CLK_APPLY", 1);
    CHECK(waitState(d, 7, 2000));
    CHECK(d->getString(d->findParam("STATUS")).find("ext_ref_mhz") != std::string::npos);

    /* INTERNAL again: READY. */
    sim->setReference(1, 10);
    put(d, "CLK_SOURCE", 0);
    put(d, "CLK_APPLY", 1);
    CHECK(waitState(d, 6));
    std::printf("%s", d->report().c_str());
}

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    registerBuiltinDrivers();
    std::string e;
    CHECK(hal::board().loadText(kBoard, "test.hal", e));
    testCard();
    testDriver();
    std::printf("%s: %d failure(s)\n", g_failures ? "Clk104Test FAILED" : "Clk104Test PASSED", g_failures);
    return g_failures == 0 ? 0 : 1;
}
