// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file LlrfDsp.cpp
 * @brief Pulse processing for llrfApp: see LlrfDsp.h.
 */
#include "LlrfDsp.h"

#include <cmath>

namespace llrf {

namespace {
const double kPi = 3.14159265358979323846;
const double kDeg = 180.0 / kPi;
const double kFullScale = 32767.0;

/** @brief Difference a - b wrapped into (-180, 180]. */
double wrapDeg(double d)
{
    while(d > 180.0) d -= 360.0;
    while(d <= -180.0) d += 360.0;
    return d;
}
} // namespace

/**
 * @brief I is the low 16 bits, Q the high 16 bits of each 32-bit word, both
 *        signed: the casts to int16_t restore the sign. amplitude = sqrt(I^2 +
 *        Q^2), phase = atan2(Q, I), which gives the right quadrant (-180..180
 *        degrees).
 */
void iqToAmplitudePhase(const uint32_t* words, std::size_t samples, double ampCal,
                        std::vector<double>& amplitude, std::vector<double>& phaseDeg)
{
    amplitude.resize(samples);
    phaseDeg.resize(samples);
    const double scale = ampCal / kFullScale;
    for(std::size_t k = 0; k < samples; ++k)
    {
        const double i = static_cast<int16_t>(words[k] & 0xFFFFu);
        const double q = static_cast<int16_t>(words[k] >> 16);
        amplitude[k] = std::sqrt(i * i + q * q) * scale;
        phaseDeg[k] = std::atan2(q, i) * kDeg;
    }
}

/**
 * @brief Mean and RMS over the window.
 *
 * The phase needs care: the ordinary mean of 179 and -179 degrees is 0, but the
 * true mean is 180. The circular mean averages the unit vectors (cos, sin)
 * instead, and the RMS uses wrapped differences from that mean.
 */
FlatTop flatTop(const std::vector<double>& amplitude, const std::vector<double>& phaseDeg,
                std::size_t start, std::size_t length)
{
    FlatTop r;
    if(start >= amplitude.size() || length == 0)
        return r;
    const std::size_t end = start + length < amplitude.size() ? start + length : amplitude.size();
    const std::size_t n = end - start;

    double sum = 0, sumSq = 0, c = 0, s = 0;
    for(std::size_t k = start; k < end; ++k)
    {
        sum += amplitude[k];
        sumSq += amplitude[k] * amplitude[k];
        c += std::cos(phaseDeg[k] / kDeg);
        s += std::sin(phaseDeg[k] / kDeg);
    }
    r.samples = n;
    r.amplitude = sum / n;
    // Variance = mean of squares - square of the mean; rounding can make it a
    // tiny negative number, hence the check.
    const double var = sumSq / n - r.amplitude * r.amplitude;
    r.amplitudeRms = var > 0 ? std::sqrt(var) : 0.0;
    r.phaseDeg = std::atan2(s, c) * kDeg;         // circular mean: no jump at +-180

    double dev = 0;
    for(std::size_t k = start; k < end; ++k)
    {
        const double d = wrapDeg(phaseDeg[k] - r.phaseDeg);
        dev += d * d;
    }
    r.phaseRmsDeg = std::sqrt(dev / n);
    return r;
}

} // namespace llrf
