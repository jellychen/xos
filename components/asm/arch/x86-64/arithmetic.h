/**
 * @file arithmetic.h
 * @brief Selects AMD64 scalar instructions with alias-safe implicit-register handling.
 */

#ifndef XOS_ASM_ARCH_X86_64_ARITHMETIC_H
#define XOS_ASM_ARCH_X86_64_ARITHMETIC_H

#include "features.h"
#include "operands.h"

namespace XOS::ASM::Detail::Amd64 {

/**
 * @brief Converts a condition code into a full register containing zero or one.
 * @param out Borrowed instruction buffer.
 * @param d Allocated destination, distinct from the RAX temporary.
 * @param cc Low four bits of the SETcc instruction.
 */
inline void Boolean(Buffer& out, unsigned d, unsigned cc) noexcept {
    out.Bytes({0x0f, static_cast<std::uint8_t>(0x90 | cc), 0xc0});
    Sse2::Op(out, 0xb6, d, 0, 0);
}

/**
 * @brief Encodes a nontrapping quotient or remainder using the native divide instruction.
 * @param out Borrowed instruction buffer.
 * @param op Width-independent quotient or remainder operation.
 * @param d Assigned destination register.
 * @param a Dividend register.
 * @param b Divisor register.
 * @param wide True for a 64-bit operation.
 */
inline void Divide(Buffer& out, Opcode op, unsigned d, unsigned a, unsigned b, bool wide) noexcept {
    using enum Opcode;

    /*
     * DIV and IDIV reserve RDX:RAX. Move a divisor in RDX to RCX
     * temporarily and keep the remaining live word in volatile XMM2.
     */
    const bool sign      = op == SDIV || op == SREM;
    const bool remainder = op == UREM || op == SREM;
    Pair(out, 0x89, a, 0, wide);
    if (b == 2) {
        Pair(out, 0x87, 1, 2);
    }
    const unsigned divisor = b == 2 ? 1 : b;
    Sse2::Op(out, 0x6e, 2, 2, 0x66, true);

    /*
     * Zero yields a zero quotient or an unchanged dividend. Handle -1
     * with modular negation to avoid signed minimum overflowing IDIV.
     */
    Pair(out, 0x85, divisor, divisor, wide);
    std::size_t zero = 0, negated = 0;
    if (remainder) {
        zero = Jump(out, 0x74);
    } else {
        const auto nonzero = Jump(out, 0x75);
        out.Bytes({0x31, 0xc0});
        zero = Jump(out, 0xeb);
        Bind(out, nonzero);
    }
    if (sign) {
        Pair(out, 0x83, 7, divisor, wide);
        out.Bytes({0xff});
        const auto normal = Jump(out, 0x75);
        if (remainder) {
            out.Bytes({0x31, 0xc0});
        } else {
            Pair(out, 0xf7, 3, 0, wide);
        }
        negated = Jump(out, 0xeb);
        Bind(out, normal);
        if (wide) {
            out.Bytes({0x48});
        }
        out.Bytes({0x99});
    } else {
        out.Bytes({0x31, 0xd2});
    }
    Pair(out, 0xf7, sign ? 7 : 6, divisor, wide);
    if (remainder) {
        Pair(out, 0x89, 2, 0, wide);
    }
    Bind(out, zero);
    if (sign) {
        Bind(out, negated);
    }
    Sse2::Op(out, 0x7e, 2, 2, 0x66, true);
    if (b == 2) {
        Pair(out, 0x87, 1, 2);
    }
    Pair(out, 0x89, 0, d);
}

/**
 * @brief Emits a shift, unary operation, widening conversion or checked arithmetic.
 * @param out Borrowed stream discarded if the leaf cannot be emitted.
 * @param ins Validated instruction with its original immediate.
 * @param d Destination register.
 * @param a First operand register.
 * @param b Second operand register.
 * @return True if the operation is complete.
 */
[[nodiscard]] inline bool
Arithmetic(Buffer& out, const Instruction& ins, unsigned d, unsigned a, unsigned b) noexcept {
    using enum Opcode;

    /*
     * Normalize parallel integer ranges. RAX never carries a live color,
     * so staging through it preserves both inputs even when d equals b.
     */
    const auto op     = ins.opcode_;
    const bool narrow = op >= ADD32 && op <= FUNNEL_RIGHT32;
    const auto kind   = narrow ? Opcode(unsigned(op) - unsigned(ADD32) + unsigned(ADD)) : op;
    const bool wide   = !narrow;
    switch (kind) {
    case UDIV:
    case UREM:
    case SDIV:
    case SREM: Divide(out, kind, d, a, b, wide); return true;
    case SELECT:
        Pair(out, 0x85, d, d);
        Pair(out, 0x89, b, 0);
        Sse2::Op(out, 0x45, 0, a, 0, true);
        break;
    case NEG:
    case NOT:
        Pair(out, 0x89, a, 0, wide);
        Pair(out, 0xf7, kind == NEG ? 3 : 2, 0, wide);
        break;
    case MIN:
    case MAX:
        Pair(out, 0x39, b, a, wide);
        Pair(out, 0x89, b, 0, wide);
        Sse2::Op(out, kind == MIN ? 0x4c : 0x4f, 0, a, 0, wide);
        break;
    case SHL:
    case LSHR:
    case ASHR:
    case ROTL:
    case ROTR: {
        /*
         * Legacy variable shifts consume CL. A register exchange is
         * reversible and does not touch the stack or require BMI2.
         */
        constexpr unsigned kGroups[] = {4, 5, 7, 0, 1};
        Pair(out, 0x89, a, 0, wide);
        if (b != 1) {
            Pair(out, 0x87, b, 1);
        }
        Pair(out, 0xd3, kGroups[unsigned(kind) - unsigned(SHL)], 0, wide);
        if (b != 1) {
            Pair(out, 0x87, b, 1);
        }
        break;
    }
    case FUNNEL_LEFT:
    case FUNNEL_RIGHT:
        Pair(out, 0x89, a, 0, wide);
        Sse2::Op(out, kind == FUNNEL_LEFT ? 0xa4 : 0xac, b, 0, 0, wide);
        out.Put(static_cast<std::uint8_t>(ins.value_ & (wide ? 63 : 31)));
        break;
    case REVERSE:
        Pair(out, 0x89, a, 0, wide);
        if (wide) {
            out.Bytes({0x48});
        }
        out.Bytes({0x0f, 0xc8});
        break;
    case CLZ:
    case CTZ:
        /*
         * BSF and BSR leave the destination undefined for zero. Replace
         * that result before the final XOR used to convert the high index.
         */
        Sse2::Op(out, kind == CLZ ? 0xbd : 0xbc, 0, a, 0, wide);
        out.Bytes({0x75, 5, 0xb8});
        out.Put((wide ? 64u : 32u) + (kind == CLZ ? (wide ? 63u : 31u) : 0));
        if (kind == CLZ) {
            out.Bytes({0x83, 0xf0, static_cast<std::uint8_t>(wide ? 63 : 31)});
        }
        break;
    case POPCOUNT:
        if (!Supports(kPopcnt)) {
            return false;
        }
        Sse2::Op(out, 0xb8, d, a, 0xf3, wide);
        return true;
    case ZEXT8:
    case ZEXT16:
    case SEXT8:
    case SEXT16: {
        /*
         * An explicit REX prefix selects SIL and DIL instead of the
         * legacy high-byte registers for byte-sized operands.
         */
        const bool sign = op == SEXT8 || op == SEXT16;
        const bool half = op == SEXT16 || op == ZEXT16;
        out.Bytes(
            {static_cast<std::uint8_t>((sign ? 0x48 : 0x40) | ((d >> 3) << 2) | (a >> 3)),
             0x0f,
             static_cast<std::uint8_t>((sign ? 0xbe : 0xb6) + half),
             static_cast<std::uint8_t>(0xc0 | ((d & 7) << 3) | (a & 7))});
        return true;
    }
    case ZEXT32: Pair(out, 0x89, a, 0, false); break;
    case SEXT32: Pair(out, 0x63, d, a); return true;
    case SWAP16:
        Pair(out, 0x89, a, 0, false);
        out.Bytes({0x66, 0xc1, 0xc0, 8});
        Sse2::Op(out, 0xb7, d, 0, 0);
        return true;
    case MUL_HIGH:
    case SMUL_HIGH:
        /*
         * The old RDX may supply an input or be live after the product.
         * Save it in an unallocated XMM register before MUL defines RDX.
         */
        Sse2::Op(out, 0x6e, 2, 2, 0x66, true);
        Pair(out, 0x89, a, 0);
        Pair(out, 0xf7, op == MUL_HIGH ? 4 : 5, b);
        Pair(out, 0x89, 2, 0);
        Sse2::Op(out, 0x7e, 2, 2, 0x66, true);
        break;
    case MUL_ADD:
    case MUL_ADD32:
        Pair(out, 0x89, a, 0, op == MUL_ADD);
        Pair(out, 0xaf, 0, b, op == MUL_ADD);
        Pair(out, 1, 0, d, op == MUL_ADD);
        return true;
    case ADD_OVERFLOW:
    case SUB_OVERFLOW:
    case MUL_OVERFLOW:
    case ADD_OVERFLOW32:
    case SUB_OVERFLOW32:
    case MUL_OVERFLOW32: {
        const bool full = op < ADD_OVERFLOW32;
        Pair(out, 0x89, a, 0, full);
        if (op == MUL_OVERFLOW || op == MUL_OVERFLOW32) {
            Pair(out, 0xaf, 0, b, full);
        } else {
            Pair(out, op == ADD_OVERFLOW || op == ADD_OVERFLOW32 ? 1 : 0x29, b, 0, full);
        }
        Boolean(out, d, 0);
        return true;
    }
    default: return false;
    }
    Pair(out, 0x89, 0, d);
    return true;
}

}

#endif
