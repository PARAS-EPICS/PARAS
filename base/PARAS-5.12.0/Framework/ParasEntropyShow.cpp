// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ParasEntropyShow.cpp
 * @brief entropyShow [words]: measure the raw output of the board's entropy
 *        source (ZYNQMP_ENTROPY: a PL TRNG, RF-ADC noise, jitter-test) before
 *        it is folded for TLS.
 *
 * Read N words (default 4096) through the same code path TLS uses
 * (paras_entropy_raw(), OSAL/FreeRTOS/zynqmp/paras_entropy.c) and print:
 *
 *   ones           fraction of 1 bits, overall and the worst bit position
 *   repeats        a word equal to the one before it, and the longest run
 *   lag-1          fraction of bits equal to the same bit of the word before;
 *                  well above 0.5 means words are read faster than the core
 *                  makes new bits (set ZYNQMP_TRNG_GAP_US)
 *   byte chi2      chi-square of the 256 byte values (255 degrees of freedom)
 *   rate           words per second through this path
 *
 * These are checks of raw words, not a certification: TLS folds 8 raw words
 * per byte, then Mbed TLS conditions them (CTR_DRBG). For a proper test save
 * a few MB (entropyShow on records, or a driver) and run NIST SP 800-90B /
 * SP 800-22 on the PC. Linux and RTEMS: the OS provides randomness, and this
 * command says so.
 */
#include "ParasEntropyShow.h"

#include "paras_config.h"

#include "OSALTime.h"

#if PARAS_SHELL
#include "Shell/CommandRegistry.h"
#endif

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

/**
 * @brief Provided by paras_entropy.c in board images; these weak defaults say
 *        "none".
 */
extern "C" __attribute__((weak)) const char* paras_entropy_source(void)
{
    return 0;
}
extern "C" __attribute__((weak)) int paras_entropy_raw(uint32_t* words, std::size_t count)
{
    (void)words;
    (void)count;
    return -2;
}
extern "C" __attribute__((weak)) int paras_entropy_failed_check(void)
{
    return 0;
}
/**
 * @brief TRNG builds only (ZYNQMP_ENTROPY=trng); -2 = no TRNG in this build.
 */
extern "C" __attribute__((weak)) int paras_trng_reg_access(uint32_t offset, int write, uint32_t* value)
{
    (void)offset;
    (void)write;
    (void)value;
    return -2;
}
extern "C" __attribute__((weak)) int paras_trng_sample(uint32_t* words, uint64_t* times_us, std::size_t count,
                                                       uint32_t gap_us)
{
    (void)words;
    (void)times_us;
    (void)count;
    (void)gap_us;
    return -2;
}

namespace paras {
namespace entropy {

/**
 * @brief Statistics of n raw words: the share of one bits (overall and per
 *        bit), a chi-square over byte values, lag-1 correlation, repeats and
 *        the longest run of equal words.
 */
EntropyStats measure(const uint32_t* w, std::size_t n)
{
    EntropyStats s;
    s.words = n;
    if(n == 0)
        return s;
    uint64_t ones = 0;
    uint64_t perBit[32] = { 0 };
    uint64_t lagSame = 0;
    uint64_t bytes[256] = { 0 };
    std::size_t run = 1;
    for(std::size_t i = 0; i < n; ++i)
    {
        const uint32_t v = w[i];
        for(int b = 0; b < 32; ++b)
            if(v & (1u << b))
                ++perBit[b];
        ones += static_cast<uint64_t>(__builtin_popcount(v));
        for(int k = 0; k < 4; ++k)
            ++bytes[(v >> (8 * k)) & 0xFFu];
        if(i > 0)
        {
            lagSame += static_cast<uint64_t>(32 - __builtin_popcount(v ^ w[i - 1]));
            if(v == w[i - 1])
            {
                ++s.repeats;
                ++run;
                if(run > s.longestRun)
                    s.longestRun = run;
            }
            else
                run = 1;
        }
    }
    s.ones = static_cast<double>(ones) / (32.0 * n);
    s.worstBitOnes = 0.5;
    for(int b = 0; b < 32; ++b)
    {
        const double f = static_cast<double>(perBit[b]) / n;
        if(std::fabs(f - 0.5) > std::fabs(s.worstBitOnes - 0.5))
        {
            s.worstBitOnes = f;
            s.worstBit = b;
        }
    }
    s.lag1 = n > 1 ? static_cast<double>(lagSame) / (32.0 * (n - 1)) : 0.5;
    const double expected = 4.0 * n / 256.0;
    for(int b = 0; b < 256; ++b)
    {
        const double d = static_cast<double>(bytes[b]) - expected;
        s.chi2 += d * d / expected;
    }
    if(s.longestRun < 1)
        s.longestRun = 1;
    return s;
}

/**
 * @brief The statistics against the bands of an ideal source (4 sigma; byte
 *        chi-square about 165..345), each marked ok or suspect.
 */
std::string report(const EntropyStats& s, double wordsPerSecond)
{
    const double n = static_cast<double>(s.words);
    // 4-sigma bands for an ideal source
    const double bitBand = 4.0 * std::sqrt(0.25 / n);
    const double allBand = 4.0 * std::sqrt(0.25 / (32.0 * n));
    const double lagBand = 4.0 * std::sqrt(0.25 / (32.0 * (n - 1 > 0 ? n - 1 : 1)));
    const double chiHigh = 255.0 + 4.0 * std::sqrt(2.0 * 255.0);   // ~345
    auto mark = [](bool ok) { return ok ? "ok" : "CHECK"; };
    char b[512];
    std::string o;
    std::snprintf(b, sizeof b, "  ones       %.4f            %s (ideal 0.5 +- %.4f)\n", s.ones,
                  mark(std::fabs(s.ones - 0.5) <= allBand), allBand);
    o += b;
    std::snprintf(b, sizeof b, "  worst bit  #%-2d %.4f        %s (ideal 0.5 +- %.4f)\n", s.worstBit, s.worstBitOnes,
                  mark(std::fabs(s.worstBitOnes - 0.5) <= bitBand), bitBand);
    o += b;
    std::snprintf(b, sizeof b, "  repeats    %zu, longest run %zu  %s (ideal 0)\n", s.repeats, s.longestRun,
                  mark(s.repeats == 0));
    o += b;
    std::snprintf(b, sizeof b, "  lag-1      %.4f            %s (ideal 0.5 +- %.4f; high: reads faster than new bits)\n",
                  s.lag1, mark(std::fabs(s.lag1 - 0.5) <= lagBand), lagBand);
    o += b;
    std::snprintf(b, sizeof b, "  byte chi2  %.1f             %s (ideal ~255, above %.0f is unlikely)\n", s.chi2,
                  mark(s.chi2 < chiHigh && s.chi2 > 255.0 - 4.0 * std::sqrt(510.0)), chiHigh);
    o += b;
    if(wordsPerSecond > 0)
    {
        std::snprintf(b, sizeof b, "  rate       %.0f words/s (%.0f bytes/s for TLS after folding)\n", wordsPerSecond,
                      wordsPerSecond / 8.0);
        o += b;
    }
    return o;
}

#if PARAS_SHELL
/**
 * @brief Shell command entropyShow [words] (64..1048576, default 4096): sample
 *        the hardware entropy source and report its quality.
 */
void registerCommands(shell::CommandRegistry& registry)
{
    shell::CommandInfo show;
    show.name = "entropyShow";
    show.usage = "entropyShow [words]";
    show.description = "Read raw words from the board's TLS entropy source and measure them";
    show.handler = [](const std::vector<std::string>& args, const shell::CommandContext& context) -> int
    {
        long n = 4096;
        if(args.size() == 2)
        {
            char* end = 0;
            n = std::strtol(args[1].c_str(), &end, 10);
            if(*end != '\0' || n < 64 || n > 1048576)
            {
                context.write("Usage: entropyShow [words]   (64..1048576, default 4096)\n");
                return 1;
            }
        }
        else if(args.size() > 2)
        {
            context.write("Usage: entropyShow [words]\n");
            return 1;
        }
        const char* source = paras_entropy_source();
        if(source == 0)
        {
            context.write("entropyShow: no hardware entropy source in this build "
                          "(Linux/RTEMS: the OS provides randomness; boards: ZYNQMP_ENTROPY)\n");
            return 1;
        }
        std::vector<uint32_t> words(static_cast<std::size_t>(n));
        const uint64_t t0 = pva::osal::monotonicMicroseconds();
        const int got = paras_entropy_raw(words.data(), words.size());
        const uint64_t t1 = pva::osal::monotonicMicroseconds();
        if(got <= 0)
        {
            context.write(std::string("entropyShow: ") + source + ": the source could not be read\n");
            return 1;
        }
        std::string o = std::string("entropy source: ") + source + "\n";
        if(paras_entropy_failed_check())
            o += "NOTE: this source failed its stuck check at start-up; TLS stays stopped until the board restarts\n";
        char b[160];
        std::snprintf(b, sizeof b, "%d raw words, first:", got);
        o += b;
        for(int i = 0; i < 8 && i < got; ++i)
        {
            std::snprintf(b, sizeof b, " %08x", words[static_cast<std::size_t>(i)]);
            o += b;
        }
        o += "\n";
        const double seconds = static_cast<double>(t1 - t0) / 1e6;
        o += report(measure(words.data(), static_cast<std::size_t>(got)), seconds > 0 ? got / seconds : 0.0);
        o += "  (raw words; TLS folds 8 per byte and conditions them: CHECK on raw bits is common,\n"
             "   but repeats or a high lag-1 mean the core is read too fast or is stuck)\n";
        context.write(o);
        return 0;
    };
    registry.add(show);

    shell::CommandInfo reg;
    reg.name = "trngReg";
    reg.usage = "trngReg <offset> [value]";
    reg.description = "Read, or write then read back, one register of the PL TRNG core (offset 0x0..0xFC)";
    reg.handler = [](const std::vector<std::string>& args, const shell::CommandContext& context) -> int
    {
        if(args.size() != 2 && args.size() != 3)
        {
            context.write("Usage: trngReg <offset> [value]   (offset 0x0..0xFC, 4-aligned; numbers in C syntax)\n");
            return 1;
        }
        char* end = 0;
        const unsigned long offset = std::strtoul(args[1].c_str(), &end, 0);
        if(*end != '\0' || offset > 0xFCu || (offset & 3u) != 0u)
        {
            context.write("trngReg: offset must be 0x0..0xFC and a multiple of 4\n");
            return 1;
        }
        uint32_t value = 0;
        if(args.size() == 3)
        {
            const unsigned long v = std::strtoul(args[2].c_str(), &end, 0);
            if(*end != '\0' || v > 0xFFFFFFFFul)
            {
                context.write("trngReg: value must be a 32-bit number\n");
                return 1;
            }
            value = static_cast<uint32_t>(v);
            const int rc = paras_trng_reg_access(static_cast<uint32_t>(offset), 1, &value);
            if(rc == -2)
            {
                context.write("trngReg: no PL TRNG in this build (ZYNQMP_ENTROPY=trng)\n");
                return 1;
            }
        }
        const int rc = paras_trng_reg_access(static_cast<uint32_t>(offset), 0, &value);
        if(rc == -2)
        {
            context.write("trngReg: no PL TRNG in this build (ZYNQMP_ENTROPY=trng)\n");
            return 1;
        }
        char b[96];
        std::snprintf(b, sizeof b, "+0x%02lx = 0x%08lx (%lu)\n", offset, static_cast<unsigned long>(value),
                      static_cast<unsigned long>(value));
        context.write(b);
        return 0;
    };
    registry.add(reg);

    shell::CommandInfo sample;
    sample.name = "trngSample";
    sample.usage = "trngSample [count] [gap_us]";
    sample.description = "Read raw TRNG words with a chosen gap; shows how often the core makes a new word";
    sample.handler = [](const std::vector<std::string>& args, const shell::CommandContext& context) -> int
    {
        long count = 32, gap = -1;
        char* end = 0;
        if(args.size() > 3)
        {
            context.write("Usage: trngSample [count] [gap_us]   (count 2..256, default 32; gap 0..1000000 us, "
                          "default the build's ZYNQMP_TRNG_GAP_US)\n");
            return 1;
        }
        if(args.size() >= 2)
        {
            count = std::strtol(args[1].c_str(), &end, 0);
            if(*end != '\0' || count < 2 || count > 256)
            {
                context.write("trngSample: count must be 2..256\n");
                return 1;
            }
        }
        if(args.size() == 3)
        {
            gap = std::strtol(args[2].c_str(), &end, 0);
            if(*end != '\0' || gap < 0 || gap > 1000000)
            {
                context.write("trngSample: gap must be 0..1000000 us\n");
                return 1;
            }
        }
        std::vector<uint32_t> words(static_cast<std::size_t>(count));
        std::vector<uint64_t> times(static_cast<std::size_t>(count));
        // 0xFFFFFFFF: the build's gap (ZYNQMP_TRNG_GAP_US), as TLS reads it
        const uint32_t gapUs = gap < 0 ? 0xFFFFFFFFu : static_cast<uint32_t>(gap);
        const int got = paras_trng_sample(words.data(), times.data(), words.size(), gapUs);
        if(got == -2)
        {
            context.write("trngSample: no PL TRNG in this build (ZYNQMP_ENTROPY=trng)\n");
            return 1;
        }
        std::string o;
        char b[128];
        if(gap < 0)
            std::snprintf(b, sizeof b, "%d words, gap as built (%s) (time since the first read, us):\n", got,
                          paras_entropy_source() ? "see entropyShow" : "?");
        else
            std::snprintf(b, sizeof b, "%d words, gap %ld us (time since the first read, us):\n", got, gap);
        o += b;
        std::size_t changes = 0, run = 1, longest = 1;
        uint64_t firstChange = 0, lastChange = 0;
        for(int i = 0; i < got; ++i)
        {
            const bool changed = i > 0 && words[i] != words[i - 1];
            if(i > 0)
            {
                if(changed)
                {
                    if(changes == 0)
                        firstChange = times[i];
                    lastChange = times[i];
                    ++changes;
                    run = 1;
                }
                else if(++run > longest)
                    longest = run;
            }
            std::snprintf(b, sizeof b, "  %3d  %8llu  %08lx%s\n", i, static_cast<unsigned long long>(times[i]),
                          static_cast<unsigned long>(words[i]), i > 0 && !changed ? "  (same)" : "");
            o += b;
        }
        std::snprintf(b, sizeof b, "%lu change(s) in %d reads, longest run of one value %lu\n",
                      static_cast<unsigned long>(changes), got, static_cast<unsigned long>(longest));
        o += b;
        if(changes == 0)
            o += "the value never changed: is the core enabled (trngReg <enable offset>) and clocked?\n";
        else if(changes >= 2)
        {
            const double per = static_cast<double>(lastChange - firstChange) / static_cast<double>(changes - 1);
            std::snprintf(b, sizeof b, "about %.1f us between new words: set ZYNQMP_TRNG_GAP_US above that\n", per);
            o += b;
        }
        context.write(o);
        return 0;
    };
    registry.add(sample);
}
#else
void registerCommands(shell::CommandRegistry&) {}
#endif

} // namespace entropy
} // namespace paras
