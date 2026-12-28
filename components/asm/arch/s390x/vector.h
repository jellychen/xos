/**
 * @file vector.h
 * @brief Emits SystemZ vector conversions, indexed loads and binary32 operations on z13.
 */

#ifndef XOS_ASM_ARCH_S390X_VECTOR_H
#define XOS_ASM_ARCH_S390X_VECTOR_H

#include "../buffer.h"

namespace XOS::ASM::Detail {

/**
 * @brief Emits a six-byte instruction with a frame-relative argument.
 * @param out Borrowed big-endian instruction buffer.
 * @param prefix First two bytes, including the register and optional index.
 * @param offset Byte displacement in the logical register file.
 * @param suffix Last two bytes containing the operation and optional lane.
 */
inline void ZFrame(Buffer& out, unsigned prefix, unsigned offset, unsigned suffix) noexcept {
    /*
     * Physical addresses include the 160-byte argument area. All logical
     * homes fit into the low twelve bits of a displacement relative to r15.
     */
    out.Put((prefix << 16) | 0xf000u | (offset + 160));
    out.Put(static_cast<std::uint16_t>(suffix));
}

/**
 * @brief Packs the four sign bits into a zero-extended scalar.
 * @param out Borrowed instruction buffer.
 * @param source Byte offset of the input group.
 * @param dest Byte offset of the scalar result.
 */
inline void ZSignMask(Buffer& out, unsigned source, unsigned dest) noexcept {
    /*
     * Shift lane zero into position, then rotate and insert one bit per
     * remaining lane. SystemZ numbers bits from the most significant end.
     */
    ZFrame(out, 0xe320, source, 0x16);
    out.Bytes({0xeb, 0x22, 0, 31, 0, 0x0c});
    for (unsigned i = 1; i < 4; ++i) {
        const auto bit = static_cast<std::uint8_t>(63 - i);
        ZFrame(out, 0xe330, source + i * 4, 0x16);
        out.Bytes({0xec, 0x23, bit, bit, static_cast<std::uint8_t>(33 + i), 0x55});
    }
    ZFrame(out, 0xe320, dest, 0x24);
}

/**
 * @brief Gathers words using full-width unsigned indices.
 * @param out Borrowed instruction buffer.
 * @param source Byte offset of the lookup table.
 * @param indices Byte offset of the index group.
 * @param dest Byte offset of the result.
 */
inline void ZShuffle(Buffer& out, unsigned source, unsigned indices, unsigned dest) noexcept {
    /*
     * Reserve r1 for the index and r2 through r5 for the four results.
     * JHE skips the shift and load when the index is too large.
     */
    for (unsigned i = 0; i < 4; ++i) {
        const unsigned reg = (2 + i) << 4;
        ZFrame(out, 0xe310, indices + 4 * i, 0x16);
        out.Put(0xa7090000u | (reg << 16));
        out.Bytes({0xc2, 0x1f, 0, 0, 0, 4});
        out.Put(0xa7a40008u);
        out.Bytes({0xeb, 0x11, 0, 2, 0, 0x0d});
        ZFrame(out, 0xe301 | reg, source, 0x16);
    }
    for (unsigned i = 0; i < 4; ++i) {
        out.Put(0x5000f000u | ((2 + i) << 20) | (160 + dest + 4 * i));
    }
}

/**
 * @brief Emits four binary32 operations using the z13 scalar floating facility.
 * @param out Borrowed instruction buffer.
 * @param op Validated opcode from V_FADD through V_FDIV.
 * @param left Byte offset of the first input.
 * @param right Byte offset of the second input.
 * @param dest Byte offset of the output group.
 */
inline void ZFloat(Buffer& out, Opcode op, unsigned left, unsigned right, unsigned dest) noexcept {
    /*
     * z13 lacks packed single precision. Each memory operand feeds one
     * volatile floating register. Delay stores until all inputs are consumed.
     */
    constexpr unsigned kOps[] = {0x0a, 0x0b, 0x17, 0x0d};
    const unsigned     code   = kOps[unsigned(op) - unsigned(Opcode::V_FADD)];
    for (unsigned i = 0; i < 4; ++i) {
        out.Put(0x7800f000u | (i << 20) | (160 + left + 4 * i));
        ZFrame(out, 0xed00u | (i << 4), right + 4 * i, code);
    }
    for (unsigned i = 0; i < 4; ++i) {
        out.Put(0x7000f000u | (i << 20) | (160 + dest + 4 * i));
    }
}

}

#endif
