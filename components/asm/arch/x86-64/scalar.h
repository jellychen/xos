/**
 * @file scalar.h
 * @brief Encodes AMD64 scalar floating point and sequentially consistent memory operations.
 */

#ifndef XOS_ASM_ARCH_X86_64_SCALAR_H
#define XOS_ASM_ARCH_X86_64_SCALAR_H

#include "conversion.h"
#include "features.h"

namespace XOS::ASM::Detail::Amd64 {

/**
 * @brief Emits scalar SSE2 operations and selects FMA only on capable hosts.
 * @param out Borrowed output buffer.
 * @param op Floating-point opcode.
 * @param d General register receiving the result bits.
 * @param a First general register input.
 * @param b Second general register input.
 * @return True when the complete operation was emitted.
 */
[[nodiscard]] inline bool
Float(Buffer& out, Opcode op, unsigned d, unsigned a, unsigned b) noexcept {
    using enum Opcode;
    using Sse2::Op;

    /*
     * Keep XMM0 through XMM2 outside the allocation mask. The output width
     * differs from the input width only for explicit changes of precision.
     */
    const bool     wide   = (op >= F64_ADD && op <= F64_TO_U64) || op == F64_TO_F32;
    const auto     kind   = op >= F64_ADD && op <= F64_TO_U64
                                ? Opcode(unsigned(op) - unsigned(F64_ADD) + unsigned(F32_ADD))
                                : op;
    const unsigned prefix = wide ? 0xf2 : 0xf3;
    if (kind == F32_NEG || kind == F32_ABS || kind == F32_COPYSIGN) {
        /*
         * XOR and BTR isolate the source sign without modifying any
         * exponent or NaN payload bit. BTC toggles the sign for negation.
         */
        Pair(out, 0x89, a, 0, wide);
        if (kind == F32_COPYSIGN) {
            Pair(out, 0x31, b, 0, wide);
        }
        Op(out, 0xba, kind == F32_NEG ? 7 : 6, 0, 0, wide);
        out.Put(static_cast<std::uint8_t>(wide ? 63 : 31));
        if (kind == F32_COPYSIGN) {
            Pair(out, 0x31, b, 0, wide);
        }
        Pair(out, 0x89, 0, d);
        return true;
    }
    if (kind >= F32_TO_S32 && kind <= F32_TO_U64) {
        ToInteger(out, kind, d, a, wide);
        return true;
    }
#if defined(__clang__)
    if (kind == F32_MIN || kind == F32_MAX) {
        /*
         * Clang selects the first operand on a tie. SSE2 selects the
         * second, so reverse the operands and bypass MIN or MAX when
         * the original first operand is unordered.
         */
        Op(out, 0x6e, 0, a, 0x66, wide);
        Op(out, 0x6e, 1, b, 0x66, wide);
        Op(out, 0x2e, 0, 0, wide ? 0x66 : 0);
        const auto unordered = Jump(out, 0x7a);
        Op(out, kind == F32_MIN ? 0x5d : 0x5f, 1, 0, prefix);
        Bind(out, unordered);
        Op(out, 0x7e, 1, d, 0x66, wide);
        return true;
    }
#endif
    if (kind == F32_FMA) {
        /*
         * AVX requires operating-system support for the extended state.
         * Without it, preserve single rounding through the runtime function.
         */
        if (!Supports(kFma)) {
            return false;
        }
        Op(out, 0x6e, 0, d, 0x66, wide);
        Op(out, 0x6e, 1, a, 0x66, wide);
        Op(out, 0x6e, 2, b, 0x66, wide);
        out.Bytes({0xc4, 0xe2, static_cast<std::uint8_t>(wide ? 0xf1 : 0x71), 0xb9, 0xc2});
        Op(out, 0x7e, 0, d, 0x66, wide);
        return true;
    }
    if (kind == F32_FROM_U64) {
        FromUnsigned(out, a, prefix);
    } else if (kind == F32_FROM_S64 || kind == F32_FROM_S32 || kind == F32_FROM_U32) {
        /*
         * Convert an unsigned word through its zero-extended signed
         * doubleword. Every uint32_t fits into that intermediate exactly.
         */
        if (kind == F32_FROM_U32) {
            Pair(out, 0x89, a, 0, false);
            a = 0;
        }
        Op(out, 0x2a, 0, a, prefix, kind != F32_FROM_S32);
    } else if (kind == F32_SQRT || op == F32_TO_F64 || op == F64_TO_F32) {
        Op(out, 0x6e, 0, a, 0x66, wide);
        Op(out, kind == F32_SQRT ? 0x51 : 0x5a, 0, 0, prefix);
    } else if (kind >= F32_EQ && kind <= F32_UNORDERED) {
        /*
         * GT and GE reverse operands to reuse the ordered LT and LE
         * predicates. CMPSS and CMPSD produce an all-ones true mask.
         */
        constexpr std::uint8_t kPredicates[] = {0, 4, 1, 2, 1, 2, 7, 3};
        const bool             reverse       = kind == F32_GT || kind == F32_GE;
        Op(out, 0x6e, 0, reverse ? b : a, 0x66, wide);
        Op(out, 0x6e, 1, reverse ? a : b, 0x66, wide);
        Op(out, 0xc2, 0, 1, prefix);
        out.Put(kPredicates[unsigned(kind) - unsigned(F32_EQ)]);
        Op(out, 0x7e, 0, d);
        Pair(out, 0x83, 4, d, false);
        out.Bytes({1});
        return true;
    } else if (kind >= F32_ADD && kind <= F32_DIV) {
        constexpr unsigned kOps[] = {0x58, 0x5c, 0x59, 0x5e};
        Op(out, 0x6e, 0, a, 0x66, wide);
        Op(out, 0x6e, 1, b, 0x66, wide);
        Op(out, kOps[unsigned(kind) - unsigned(F32_ADD)], 0, 1, prefix);
    } else {
        return false;
    }
    Op(out, 0x7e, 0, d, 0x66, op == F32_TO_F64 || (wide && op != F64_TO_F32));
    return true;
}

/**
 * @brief Emits an aligned AMD64 atomic operation using TSO and locked instructions.
 * @param out Borrowed native stream.
 * @param op Validated atomic opcode.
 * @param d Result register or expected value for compare exchange.
 * @param a Address in a volatile register outside the SP and BP register families.
 * @param b New value or addend in an allocated register.
 */
inline void Atomic(Buffer& out, Opcode op, unsigned d, unsigned a, unsigned b) noexcept {
    /*
     * Aligned loads are already ordered. Stores use the implicitly locked
     * memory form of XCHG. RAX stages destructive operations so a source
     * remains valid even if it also holds the address.
     */
    const unsigned size = (unsigned(op) - unsigned(Opcode::ATOMIC_LOAD8)) / 5;
    const unsigned kind = AtomicKind(op);
    const bool     wide = size == 3;
    if (!kind) {
        if (size < 2) {
            Sse2::Op(out, 0xb6 + size, d, a, 0, false, true);
        } else {
            out.Bytes(
                {static_cast<std::uint8_t>((wide ? 0x48 : 0x40) | ((d >> 3) << 2) | (a >> 3)),
                 0x8b,
                 static_cast<std::uint8_t>(((d & 7) << 3) | (a & 7))});
        }
        return;
    }

    /*
     * CMPXCHG takes the expected word in the accumulator and the desired
     * value in ModRM.reg. XADD and XCHG instead return the old value there.
     */
    const unsigned reg = kind == 4 ? b : 0;
    Pair(out, 0x89, kind == 4 ? d : b, 0, wide);
    if (kind >= 3) {
        out.Bytes({0xf0});
    }
    if (size == 1) {
        out.Bytes({0x66});
    }
    out.Put(static_cast<std::uint8_t>((wide ? 0x48 : 0x40) | ((reg >> 3) << 2) | (a >> 3)));
    if (kind >= 3) {
        out.Bytes({0x0f});
    }
    const unsigned code = kind == 4 ? 0xb0 : kind == 3 ? 0xc0 : 0x86;
    out.Bytes(
        {static_cast<std::uint8_t>(code + (size != 0)),
         static_cast<std::uint8_t>(((reg & 7) << 3) | (a & 7))});
    if (kind != 1) {
        if (size < 2) {
            Sse2::Op(out, 0xb6 + size, d, 0, 0);
        } else {
            Pair(out, 0x89, 0, d, wide);
        }
    }
}

}

#endif
