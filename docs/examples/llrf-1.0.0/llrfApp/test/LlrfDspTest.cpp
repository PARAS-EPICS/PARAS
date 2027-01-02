// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file LlrfDspTest.cpp
 * @brief Unit test of LlrfDsp on the PC: known I/Q in, known amplitude/phase out.
 *   make test   (runs O.LINUX/LlrfDspTest)
 */
#include "LlrfDsp.h"

#include <cmath>
#include <cstdio>
#include <vector>

static int failures = 0;

/** @brief Count a check of `got` against `want`; print it when it fails. */
static void check(bool ok, const char* what, double got, double want)
{
    std::printf("%s %-40s got %10.4f want %10.4f\n", ok ? "PASS" : "FAIL", what, got, want);
    if(!ok)
        ++failures;
}

/**
 * @brief Builds a DMA word the way the FPGA does: Q in the high 16 bits, I in
 *        the low 16, so the test feeds the DSP exactly what it gets on the
 *        board.
 */
static uint32_t pack(double i, double q)
{
    const int16_t ii = static_cast<int16_t>(std::lround(i));
    const int16_t qq = static_cast<int16_t>(std::lround(q));
    return (static_cast<uint32_t>(static_cast<uint16_t>(ii))) | (static_cast<uint32_t>(static_cast<uint16_t>(qq)) << 16);
}

/**
 * @brief Known inputs with known answers: a fixed amplitude and phase, a phase
 *        around +-180 degrees (where a plain mean would fail), a window
 *        entirely outside the pulse (nothing to measure).
 */
int main()
{
    const double kPi = 3.14159265358979323846;
    // 1000 samples at half scale, phase 30 degrees
    std::vector<uint32_t> words;
    for(int k = 0; k < 1000; ++k)
        words.push_back(pack(16383.5 * std::cos(30 * kPi / 180), 16383.5 * std::sin(30 * kPi / 180)));
    std::vector<double> amp, ph;
    llrf::iqToAmplitudePhase(words.data(), words.size(), 10.0, amp, ph);
    llrf::FlatTop ft = llrf::flatTop(amp, ph, 100, 800);
    check(std::fabs(ft.amplitude - 5.0) < 1e-3, "amplitude 5 MV (half of AMP_CAL 10)", ft.amplitude, 5.0);
    check(std::fabs(ft.phaseDeg - 30.0) < 0.01, "phase 30 deg", ft.phaseDeg, 30.0);
    check(ft.samples == 800, "window samples", static_cast<double>(ft.samples), 800);

    // phase around +-180: the circular mean must not average to 0
    words.clear();
    for(int k = 0; k < 100; ++k)
    {
        const double p = (k % 2 ? 179.0 : -179.0) * kPi / 180;
        words.push_back(pack(20000 * std::cos(p), 20000 * std::sin(p)));
    }
    llrf::iqToAmplitudePhase(words.data(), words.size(), 10.0, amp, ph);
    ft = llrf::flatTop(amp, ph, 0, 100);
    check(std::fabs(std::fabs(ft.phaseDeg) - 180.0) < 0.01, "phase mean at the +-180 wrap", std::fabs(ft.phaseDeg), 180.0);
    check(std::fabs(ft.phaseRmsDeg - 1.0) < 0.01, "phase rms across the wrap", ft.phaseRmsDeg, 1.0);

    // window outside the pulse
    ft = llrf::flatTop(amp, ph, 5000, 10);
    check(ft.samples == 0, "window outside the pulse", static_cast<double>(ft.samples), 0);

    std::printf("%s: %d failure(s)\n", failures ? "FAILED" : "OK", failures);
    return failures ? 1 : 0;
}
