/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef LLRF_DSP_H
#define LLRF_DSP_H
/**
 * @file LlrfDsp.h
 * @brief Pulse processing for llrfApp: plain C++ on arrays, no HAL, no OSAL, no
 *        records.
 *
 * The same code runs in the IOC on the board and in a unit test on the PC
 * (llrfApp/test/LlrfDspTest.cpp).
 */
#include <cstddef>
#include <stdint.h>
#include <vector>

namespace llrf {

/* Raw DMA words (I in bits 15..0, Q in 31..16, signed) to amplitude
 * (full scale 32767 counts = ampCal) and phase in degrees (-180..180]. */
/**
 * @brief Each sample is a point (I, Q) in the plane: its distance from the
 *        origin is the amplitude, its angle the phase.
 */
void iqToAmplitudePhase(const uint32_t* words, std::size_t samples, double ampCal,
                        std::vector<double>& amplitude, std::vector<double>& phaseDeg);

/* Statistics over the flat top [start, start + length) of one pulse. */
/**
 * @brief An RF pulse fills the cavity, stays flat, then decays; the beam passes
 *        during the flat top, so that is where amplitude and phase are
 *        measured.
 */
struct FlatTop
{
    double amplitude = 0;       ///< mean
    double amplitudeRms = 0;    ///< standard deviation
    double phaseDeg = 0;        ///< circular mean
    double phaseRmsDeg = 0;     ///< standard deviation around that mean
    std::size_t samples = 0;    ///< samples used (0: window outside the pulse)
};
FlatTop flatTop(const std::vector<double>& amplitude, const std::vector<double>& phaseDeg,
                std::size_t start, std::size_t length);

} // namespace llrf

#endif
