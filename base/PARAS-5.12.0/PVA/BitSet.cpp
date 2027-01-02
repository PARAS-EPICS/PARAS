// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file BitSet.cpp
 * @brief pvAccess BitSet: one bit per field offset, sent with every GET/MONITOR
 *        reply to say which fields follow.
 *
 * Setting a structure's bit means "all of it".
 */
#include "BitSet.h"

BitSet::BitSet()
{
}

void BitSet::clear()
{
    words.clear();
}

void BitSet::set(size_t bit)
{
    size_t wordIndex = bit / 64;
    size_t bitIndex  = bit % 64;

    if(wordIndex >= words.size())
        words.resize(wordIndex + 1, 0);

    words[wordIndex] |=
        (uint64_t(1) << bitIndex);
}

void BitSet::reset(size_t bit)
{
    size_t wordIndex = bit / 64;
    size_t bitIndex  = bit % 64;

    if(wordIndex >= words.size())
        return;

    words[wordIndex] &=
        ~(uint64_t(1) << bitIndex);

    trim();
}

bool BitSet::test(size_t bit) const
{
    size_t wordIndex = bit / 64;
    size_t bitIndex  = bit % 64;

    if(wordIndex >= words.size())
        return false;

    return
        (words[wordIndex] &
         (uint64_t(1) << bitIndex)) != 0;
}

bool BitSet::empty() const
{
    return words.empty();
}

size_t BitSet::size() const
{
    return words.size() * 64;
}

/**
 * @brief The bytes needed up to the highest set bit (0 for an empty set): what
 *        goes on the wire.
 */
size_t BitSet::byteSize() const
{
    if(words.empty())
        return 0;

    /*
     * Find highest non-zero word.
     */
    size_t wordIndex = words.size();

    while(wordIndex > 0 &&
          words[wordIndex - 1] == 0)
    {
        --wordIndex;
    }

    if(wordIndex == 0)
        return 0;

    uint64_t value = words[wordIndex - 1];

    size_t bytes = 8;

    while(bytes > 0)
    {
        uint8_t b =
            static_cast<uint8_t>(
                (value >> ((bytes - 1) * 8)) & 0xFF);

        if(b != 0)
            break;

        --bytes;
    }

    return (wordIndex - 1) * 8 + bytes;
}

uint8_t BitSet::byte(size_t index) const
{
    size_t wordIndex = index / 8;
    size_t byteIndex = index % 8;

    if(wordIndex >= words.size())
        return 0;

    return static_cast<uint8_t>(
        (words[wordIndex] >> (byteIndex * 8)) &
        0xFF);
}

void BitSet::trim()
{
    while(!words.empty() &&
          words.back() == 0)
    {
        words.pop_back();
    }
}

void BitSet::merge(const BitSet& other)
{
    if(other.words.size() > words.size())
        words.resize(other.words.size(), 0);

    for(size_t i = 0; i < other.words.size(); ++i)
        words[i] |= other.words[i];
}
