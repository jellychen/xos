/**
 * @file conversion.h
 * @brief Implements saturating scalar conversions with baseline AMD64 SSE2 instructions.
 */

#ifndef XOS_ASM_ARCH_X86_64_CONVERSION_H
#define XOS_ASM_ARCH_X86_64_CONVERSION_H

#include "operands.h"

namespace XOS::ASM::Detail::Amd64 {

/**
 * @brief Converts the full unsigned domain to a floating value in XMM0.
 * @param out Native instruction stream.
 * @param a Unsigned source register outside RAX.
 * @param prefix Scalar precision selector for the SSE2 operations.
 */
inline void FromUnsigned(Buffer& out, unsigned a, unsigned prefix) noexcept {
    /*
     * Positive signed inputs convert directly. For the upper half, shift
     * once and preserve the discarded bit as a sticky low bit for rounding.
     * Doubling the rounded value then changes only its exponent.
     */
    Pair(out, 0x89, a, 0);
    Pair(out, 0x85, 0, 0);
    const auto direct = Jump(out, 0x79);
    out.Bytes({0x48, 0xd1, 0xe8});
    const auto exact = Jump(out, 0x73);
    out.Bytes({0x0c, 1});
    Bind(out, exact);
    Sse2::Op(out, 0x2a, 0, 0, prefix, true);
    Sse2::Op(out, 0x58, 0, 0, prefix);
    const auto done = Jump(out, 0xeb);
    Bind(out, direct);
    Sse2::Op(out, 0x2a, 0, 0, prefix, true);
    Bind(out, done);
}

/**
 * @brief Loads an exact floating power of two into XMM1 using RAX as scratch.
 * @param out Native instruction stream.
 * @param wide True for binary64, false for binary32.
 * @param exponent Unbiased exponent of the first out-of-range integer.
 */
inline void Boundary(Buffer& out, bool wide, unsigned exponent) noexcept {
    if (wide) {
        out.Bytes({0x48, 0xb8});
        out.Put(Word{1023 + exponent} << 52);
    } else {
        out.Bytes({0xb8});
        out.Put((127u + exponent) << 23);
    }
    Sse2::Op(out, 0x6e, 1, 0, 0x66, wide);
}

/**
 * @brief Truncates toward zero, clamps overflow and maps unordered inputs to zero.
 * @param out Native instruction stream.
 * @param kind Conversion opcode normalized to the F32 range.
 * @param d Destination general register outside RAX.
 * @param a General register containing the input bits.
 * @param wide True for binary64, false for binary32.
 */
inline void ToInteger(Buffer& out, Opcode kind, unsigned d, unsigned a, bool wide) noexcept {
    using enum Opcode;
    using Sse2::Op;
    const unsigned prefix  = wide ? 0xf2 : 0xf3;
    const unsigned compare = wide ? 0x66 : 0;
    Op(out, 0x6e, 0, a, 0x66, wide);
    if (kind == F32_TO_S32 || kind == F32_TO_S64) {
        /*
         * CVTT produces signed minimum on every invalid conversion.
         * Keep that value for negative overflow and correct the other
         * two cases with flags from the unordered comparison.
         */
        const bool full = kind == F32_TO_S64;
        Boundary(out, wide, full ? 63 : 31);
        Op(out, 0x2e, 0, 1, compare);
        Op(out, 0x2c, d, 0, prefix, full);
        if (full) {
            out.Bytes({0x48, 0xb8});
            out.Put((Word{1} << 63) - 1);
        } else {
            out.Bytes({0xb8});
            out.Put(0x7fffffffu);
        }
        Op(out, 0x43, d, 0, 0, full);
        out.Bytes({0xb8});
        out.Put(0u);
        Op(out, 0x4a, d, 0, 0, full);
        return;
    }

    /*
     * MAX selects its second operand on unordered input. The remaining
     * values are nonnegative, so an invalid signed conversion also sorts
     * above UINT32_MAX in an unsigned 64-bit comparison.
     */
    Op(out, 0xef, 1, 1);
    Op(out, 0x5f, 0, 1, prefix);
    if (kind == F32_TO_U32) {
        Op(out, 0x2c, d, 0, prefix, true);
        out.Bytes({0xb8});
        out.Put(0xffffffffu);
        Pair(out, 0x39, 0, d);
        Op(out, 0x47, d, 0, 0, true);
        return;
    }

    /*
     * Values below 2^63 use CVTT directly. Subtracting 2^63 is exact
     * throughout the upper half. BTS restores that bit and detects
     * the invalid sentinel for inputs at or above 2^64.
     */
    Boundary(out, wide, 63);
    Op(out, 0x2e, 0, 1, compare);
    const auto direct = Jump(out, 0x72);
    Op(out, 0x5c, 0, 1, prefix);
    Op(out, 0x2c, 0, 0, prefix, true);
    out.Bytes({0x48, 0x0f, 0xba, 0xe8, 63});
    const auto restored = Jump(out, 0x73);
    out.Bytes({0x48, 0xc7, 0xc0, 0xff, 0xff, 0xff, 0xff});
    const auto done = Jump(out, 0xeb);
    Bind(out, direct);
    Op(out, 0x2c, 0, 0, prefix, true);
    Bind(out, restored);
    Bind(out, done);
    Pair(out, 0x89, 0, d);
}

}

#endif
