/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_ENTROPY_SHOW_H
#define PARAS_ENTROPY_SHOW_H
/**
 * @file ParasEntropyShow.h
 * @brief entropyShow: measure the raw words of the board's TLS entropy source
 *        (see ParasEntropyShow.cpp). measure()/report() are plain functions,
 *        unit tested on the PC.
 */
#include <cstddef>
#include <cstdint>
#include <string>

namespace paras {
namespace shell {
class CommandRegistry;
}
namespace entropy {

/**
 * @brief What entropyShow measured on raw words from the entropy source: the
 *        share of 1 bits, the worst single bit and other simple statistics.
 */
struct EntropyStats
{
    std::size_t words = 0;
    double ones = 0;            ///< fraction of 1 bits
    int worstBit = 0;           ///< bit position furthest from 0.5
    double worstBitOnes = 0.5;
    std::size_t repeats = 0;    ///< words equal to the one before
    std::size_t longestRun = 1; ///< longest run of equal words
    double lag1 = 0.5;          ///< fraction of bits equal to the previous word's
    double chi2 = 0;            ///< byte values, 255 degrees of freedom
};

EntropyStats measure(const uint32_t* words, std::size_t count);
std::string report(const EntropyStats& stats, double wordsPerSecond);

void registerCommands(shell::CommandRegistry& registry);

} // namespace entropy
} // namespace paras

#endif
