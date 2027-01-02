// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file EntropyShowTest.cpp
 * @brief Regression test of entropyShow (Framework/ParasEntropyShow.cpp): the
 *        measurements on known data (a good source, one read faster than it
 *        makes words, a shift register, a stuck source, a biased bit), the
 *        report's verdicts, and the shell command with a source, without one,
 *        after a stuck source, and with bad arguments.
 *
 * The board provides paras_entropy_source() and paras_entropy_raw()
 * (OSAL/FreeRTOS/zynqmp/paras_entropy.c); this test provides its own, so the
 * command runs as on a board.
 */
#include "ParasEntropyShow.h"
#include "Shell/CommandRegistry.h"

#include <cstdio>
#include <random>
#include <string>
#include <vector>

namespace {

/**
 * @brief What the fake entropy source gives: nothing, good words or a stuck
 *        value.
 */
enum Source { S_NONE, S_GOOD, S_STUCK };
Source g_source = S_GOOD;
std::mt19937 g_rng(20261216u);
int g_failures = 0, g_checks = 0;

void check(bool ok, const std::string& what, const std::string& detail = std::string())
{
    ++g_checks;
    if(!ok)
    {
        ++g_failures;
        std::printf("FAIL %s\n%s\n", what.c_str(), detail.c_str());
    }
}

/** @brief Run the command `args` and return what it printed. */
std::string run(paras::shell::CommandRegistry& reg, const std::vector<std::string>& args, int& status)
{
    std::string out;
    paras::shell::CommandContext ctx;
    ctx.write = [&out](const std::string& s) { out += s; };
    status = reg.find(args.at(0))->handler(args, ctx);
    return out;
}

} // namespace

/** @brief The board's hooks, as paras_entropy.c provides them. */
extern "C" const char* paras_entropy_source(void)
{
    return g_source == S_NONE ? 0 : "test source (mt19937)";
}

/** @brief Fake raw entropy source for the test. */
extern "C" int paras_entropy_raw(uint32_t* words, std::size_t count)
{
    if(g_source == S_STUCK)
        return -1;
    for(std::size_t i = 0; i < count; ++i)
        words[i] = g_rng();
    return static_cast<int>(count);
}

/**
 * @brief TRNG diagnostics hooks: a fake core with 64 registers; word changes
 *        every `g_period` reads (0 = never changes).
 */
uint32_t g_regs[64];
int g_period = 1;
bool g_trng = true;
bool g_failed = false;

/** @brief Fake health-check flag: 1 when the source is stuck. */
extern "C" int paras_entropy_failed_check(void)
{
    return g_failed ? 1 : 0;
}

/** @brief Fake TRNG register access (no TRNG: -1). */
extern "C" int paras_trng_reg_access(uint32_t offset, int write, uint32_t* value)
{
    if(!g_trng)
        return -2;
    if(offset > 0xFC || (offset & 3u) || !value)
        return -1;
    if(write)
        g_regs[offset / 4] = *value;
    else
        *value = g_regs[offset / 4];
    return 0;
}

/** @brief Fake TRNG timing sample (no TRNG: -1). */
extern "C" int paras_trng_sample(uint32_t* words, uint64_t* times, std::size_t count, uint32_t gap)
{
    if(!g_trng)
        return -2;
    const uint32_t step = gap == 0xFFFFFFFFu ? 10 : gap;
    for(std::size_t i = 0; i < count; ++i)
    {
        words[i] = g_period ? 0x1000u + static_cast<uint32_t>(i / g_period) : 0xDEADBEEFu;
        if(times)
            times[i] = i * step;
    }
    return static_cast<int>(count);
}

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    using paras::entropy::measure;
    using paras::entropy::report;

    std::vector<uint32_t> good(8192), slow(8192), shift(8192), stuck(1000, 0xDEADBEEFu), biased(8192);
    for(auto& w : good)
        w = g_rng();
    for(std::size_t i = 0; i < slow.size(); ++i)
        slow[i] = (i % 4 == 0) ? g_rng() : slow[i - 1];
    for(std::size_t i = 0; i < shift.size(); ++i)
        shift[i] = i ? (shift[i - 1] << 2) | (g_rng() & 3u) : g_rng();
    for(auto& w : biased)
        w = g_rng() | 0x00000080u;                   // bit 7 always 1

    const auto a = measure(good.data(), good.size());
    check(a.words == 8192 && a.repeats == 0 && a.longestRun == 1, "good: no repeats");
    check(a.ones > 0.49 && a.ones < 0.51 && a.lag1 > 0.49 && a.lag1 < 0.51 && a.chi2 < 345, "good: statistics",
          report(a, 0));
    check(report(a, 1000).find("CHECK") == std::string::npos, "good: every line ok", report(a, 1000));
    check(report(a, 1000).find("words/s") != std::string::npos, "rate shown when known");

    const auto b = measure(slow.data(), slow.size());
    check(b.repeats > 6000 && b.longestRun == 4 && b.lag1 > 0.8, "read too fast: repeats and lag-1", report(b, 0));
    check(report(b, 0).find("CHECK") != std::string::npos, "read too fast: flagged");

    const auto c = measure(shift.data(), shift.size());
    check(c.repeats == 0 && c.chi2 > 345, "shift register: byte chi-square", report(c, 0));

    const auto d = measure(stuck.data(), stuck.size());
    check(d.repeats == 999 && d.longestRun == 1000, "stuck: one long run", report(d, 0));

    const auto f = measure(biased.data(), biased.size());
    check(f.worstBit == 7 && f.worstBitOnes == 1.0, "biased bit found", report(f, 0));

    const auto z = measure(good.data(), 0);
    check(z.words == 0, "no words");

    // the command
    paras::shell::CommandRegistry reg;
    paras::entropy::registerCommands(reg);
    int status = -1;

    g_source = S_GOOD;
    std::string out = run(reg, { "entropyShow" }, status);
    check(status == 0 && out.find("4096 raw words") != std::string::npos &&
              out.find("test source") != std::string::npos,
          "entropyShow default", out);
    out = run(reg, { "entropyShow", "1000" }, status);
    check(status == 0 && out.find("1000 raw words") != std::string::npos, "entropyShow 1000", out);
    out = run(reg, { "entropyShow", "10" }, status);
    check(status == 1 && out.find("Usage") != std::string::npos, "too few words refused", out);
    out = run(reg, { "entropyShow", "abc" }, status);
    check(status == 1 && out.find("Usage") != std::string::npos, "text refused", out);
    out = run(reg, { "entropyShow", "64", "x" }, status);
    check(status == 1 && out.find("Usage") != std::string::npos, "extra argument refused", out);

    g_source = S_NONE;
    out = run(reg, { "entropyShow" }, status);
    check(status == 1 && out.find("no hardware entropy source") != std::string::npos, "no source", out);

    g_source = S_STUCK;
    out = run(reg, { "entropyShow" }, status);
    check(status == 1 && out.find("could not be read") != std::string::npos, "unreadable source", out);

    // ---- after a stuck source, entropyShow still reads and says so ----
    g_source = S_GOOD;
    g_failed = true;
    out = run(reg, { "entropyShow", "64" }, status);
    check(status == 0 && out.find("failed its stuck check at start-up") != std::string::npos, "stuck note", out);
    g_failed = false;

    // ---- trngReg ----
    g_regs[1] = 1;
    out = run(reg, { "trngReg", "0x4" }, status);
    check(status == 0 && out.find("+0x04 = 0x00000001") != std::string::npos, "trngReg read", out);
    out = run(reg, { "trngReg", "0x8", "0x55" }, status);
    check(status == 0 && g_regs[2] == 0x55 && out.find("0x00000055") != std::string::npos, "trngReg write", out);
    out = run(reg, { "trngReg", "0x6" }, status);
    check(status == 1 && out.find("multiple of 4") != std::string::npos, "trngReg unaligned", out);
    out = run(reg, { "trngReg", "0x100" }, status);
    check(status == 1, "trngReg past 0xFC", out);
    out = run(reg, { "trngReg", "4", "zz" }, status);
    check(status == 1 && out.find("32-bit") != std::string::npos, "trngReg bad value", out);
    out = run(reg, { "trngReg" }, status);
    check(status == 1 && out.find("Usage") != std::string::npos, "trngReg usage", out);

    // ---- trngSample ----
    g_period = 4;
    out = run(reg, { "trngSample", "16", "25" }, status);
    check(status == 0 && out.find("gap 25 us") != std::string::npos && out.find("(same)") != std::string::npos &&
              out.find("3 change(s) in 16 reads, longest run of one value 4") != std::string::npos &&
              out.find("about 100.0 us between new words") != std::string::npos,
          "trngSample measures the word period", out);
    g_period = 0;
    out = run(reg, { "trngSample" }, status);
    check(status == 0 && out.find("gap as built") != std::string::npos &&
              out.find("never changed") != std::string::npos && out.find("deadbeef") != std::string::npos,
          "trngSample on a frozen core", out);
    g_period = 1;
    out = run(reg, { "trngSample", "1" }, status);
    check(status == 1 && out.find("2..256") != std::string::npos, "trngSample count", out);
    out = run(reg, { "trngSample", "8", "-1" }, status);
    check(status == 1 && out.find("gap must be") != std::string::npos, "trngSample gap", out);
    out = run(reg, { "trngSample", "8", "1", "2" }, status);
    check(status == 1 && out.find("Usage") != std::string::npos, "trngSample usage", out);
    g_trng = false;
    out = run(reg, { "trngSample" }, status);
    check(status == 1 && out.find("no PL TRNG") != std::string::npos, "trngSample without a TRNG", out);
    out = run(reg, { "trngReg", "0" }, status);
    check(status == 1 && out.find("no PL TRNG") != std::string::npos, "trngReg without a TRNG", out);
    out = run(reg, { "trngReg", "0", "1" }, status);
    check(status == 1 && out.find("no PL TRNG") != std::string::npos, "trngReg write without a TRNG", out);

    std::printf("EntropyShowTest: %s (%d checks)\n", g_failures ? "FAIL" : "PASS", g_checks);
    return g_failures ? 1 : 0;
}
