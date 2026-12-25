/* SPDX-License-Identifier: LicenseRef-PARAS */
/*
 * BitSet.h
 *
 *  Created on: Sep 2, 2026
 *      Author: radhika
 */

#ifndef BITSET_H_
#define BITSET_H_


#include <stdint.h>
#include <stddef.h>
#include <vector>

class BitSet
{
public:

    BitSet();

    void clear();

    void set(size_t bit);

    void reset(size_t bit);

    bool test(size_t bit) const;

    bool empty() const;

    size_t size() const;

    size_t byteSize() const;

    /*
     * Return byte corresponding to BitSet byte index.
     *
     * Byte 0 contains bits 0..7
     * Byte 1 contains bits 8..15
     * etc.
     */
    uint8_t byte(size_t index) const;

    /* Set every bit that is set in `other` (bitwise OR). */
    void merge(const BitSet& other);

private:

    std::vector<uint64_t> words;

    void trim();
};






#endif /* BITSET_H_ */
