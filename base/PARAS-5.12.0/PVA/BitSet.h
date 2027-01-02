/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file BitSet.h
 * @brief pvAccess BitSet: one bit per field offset, sent with every GET/MONITOR
 *        reply to say which fields follow.
 * @date Sep 2, 2026
 * @author radhika
 */

#ifndef BITSET_H_
#define BITSET_H_


#include <stdint.h>
#include <stddef.h>
#include <vector>

/**
 * @brief A pvAccess BitSet: which fields of a structure a GET or MONITOR reply
 *        carries.
 *
 * Bit n is the field at offset n in the structure's depth-first numbering
 * (TypeDef); setting a structure's bit means all of its fields. Stored as
 * 64-bit words, encoded by Serialization as a size and then the bytes, least
 * significant first.
 */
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

    /**
     * @brief Return byte corresponding to BitSet byte index.
     *
     * Byte 0 contains bits 0..7
     * Byte 1 contains bits 8..15
     * etc.
     */
    uint8_t byte(size_t index) const;

    /** @brief Set every bit that is set in `other` (bitwise OR). */
    void merge(const BitSet& other);

private:

    std::vector<uint64_t> words;

    void trim();
};






#endif /* BITSET_H_ */
