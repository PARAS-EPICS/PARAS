// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file HostileInputTest.cpp
 * @brief Hostile input: an array whose declared element count (4.2 million) is
 *        far larger than the bytes actually received must be rejected, not
 *        allocated.
 *
 * For structure, double and string arrays.
 */
#include "PVA/Serialization.h"
#include <cassert>
#include <cstdint>
#include <cstdio>

/**
 * @brief True when an array of `arrayType` with `count` elements is refused
 *        (more than the message could hold).
 */
static bool rejectsCount(PVATypeCode arrayType, uint32_t count)
{
    TypeDef type(PVATypeCode::Struct, "hostile_test");
    type.addField(type.root(), arrayType, "value");
    type.assignOffsets();
    BitSet changed;
    changed.set(type.find("value")->offset);

    uint8_t wire[10] = {0};
    BufferWriter out(wire, sizeof(wire));
    if(!Serialization::writeSize(out, count)) return false;
    /* Remaining bytes deliberately do not contain the declared array. */
    while(out.position() < sizeof(wire)) out.writeU8(0);
    BufferReader in(wire, sizeof(wire));
    PVValue value;
    return !Serialization::readGenericPVValue(in, type, changed, value);
}

/**
 * @brief Runs the tests of this file and prints the result; a failed check
 *        makes the program fail.
 */
int main()
{
    const uint32_t hostileCount = 4200000u;
    assert(rejectsCount(PVATypeCode::StructureArray, hostileCount));
    assert(rejectsCount(PVATypeCode::DoubleArray, hostileCount));
    assert(rejectsCount(PVATypeCode::StringArray, hostileCount));
    std::puts("HostileInputTest: PASS");
    return 0;
}
