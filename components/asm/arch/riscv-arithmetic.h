/**
 * @file riscv-arithmetic.h
 * @brief Lowers single-register integer expressions for RV32 and RV64.
 */

#ifndef XOS_ASM_ARCH_RISCV_ARITHMETIC_H
#define XOS_ASM_ARCH_RISCV_ARITHMETIC_H

#include "buffer.h"
#include "riscv-registers.h"

#if defined(XOS_ASM_ARCH_RISCV32_FUNCTION_H) || defined(XOS_ASM_ARCH_RISCV64_FUNCTION_H)

namespace XOS::ASM::Detail::IntegerLeaf {

/**
 * @brief Emits a register instruction or a shift with an unsigned immediate.
 * @param out Native instruction stream.
 * @param encoding Operation and function fields, including any immediate high bits.
 * @param d Destination physical register.
 * @param a First source physical register.
 * @param b Second physical register or shift distance.
 */
inline void RiscvOp(Buffer& out, unsigned encoding, unsigned d, unsigned a, unsigned b) noexcept {
    out.Put(encoding | (d << 7) | (a << 15) | (b << 20));
}

/**
 * @brief Extends a subword and writes both result halves on RV32.
 * @param out Native instruction stream.
 * @param dest Destination allocation color.
 * @param a Physical register holding the low source bits.
 * @param width Number of low bits to preserve.
 * @param sign True to replicate the retained sign bit.
 */
inline void Extend(Buffer& out, unsigned dest, unsigned a, unsigned width, bool sign) noexcept {
    const unsigned d = Low(dest), shift = 8 * kXlen - width;
    if (width == 8 && !sign) {
        RiscvOp(out, 0x7013, d, a, 255);
    } else if (width == 32 && sign && !kPaired) {
        RiscvOp(out, 0x1b, d, a, 0);
    } else if (shift) {
        RiscvOp(out, 0x1013, d, a, shift);
        RiscvOp(out, sign ? 0x40005013 : 0x5013, d, d, shift);
    } else if (d != a) {
        RiscvOp(out, 0x13, d, a, 0);
    }
    if constexpr (kPaired) {
        RiscvOp(out, sign ? 0x40005013 : 0x13, High(dest), sign ? d : 0, sign ? 31 : 0);
    }
}

/**
 * @brief Selects register operations that do not require a paired carry chain.
 * @param out Native instruction stream.
 * @param op Validated integer opcode.
 * @param dest Destination color, also the addend for multiply-accumulate.
 * @param left First source color.
 * @param right Second source color.
 * @return True after encoding a complete operation, false when no bytes were written.
 */
[[nodiscard]] inline bool
Arithmetic(Buffer& out, Opcode op, unsigned dest, unsigned left, unsigned right) noexcept {
    const unsigned d = Low(dest);
    unsigned       a = Low(left), b = Low(right);
    switch (op) {
    case ZEXT8:
    case SEXT8:  Extend(out, dest, a, 8, op == SEXT8); return true;
    case ZEXT16:
    case SEXT16: Extend(out, dest, a, 16, op == SEXT16); return true;
    case ZEXT32:
    case SEXT32: Extend(out, dest, a, 32, op == SEXT32); return true;
    default:     break;
    }
    const bool narrow = (op >= ADD32 && op <= FUNNEL_RIGHT32) || op == MUL_ADD32;
    if (kPaired && !narrow) {
        return false;
    }
    const auto     kind    = op == MUL_ADD32 ? MUL_ADD
                             : narrow ? Opcode(unsigned(op) - unsigned(ADD32) + unsigned(ADD))
                                      : op;
    const unsigned word    = narrow && !kPaired ? 8 : 0;
    const bool     compare = kind >= EQ && kind <= SLE;

    /*
     * RV64 comparisons inspect all bits. Sign extension preserves both
     * signed and unsigned order when applied to both 32-bit operands.
     */
    if (word && compare) {
        RiscvOp(out, 0x1b, 5, a, 0);
        RiscvOp(out, 0x1b, 6, b, 0);
        a = 5;
        b = 6;
    }
    switch (kind) {
    case ADD:  RiscvOp(out, 0x33, d, a, b); break;
    case SUB:  RiscvOp(out, 0x40000033, d, a, b); break;
    case AND:  RiscvOp(out, 0x7033, d, a, b); break;
    case OR:   RiscvOp(out, 0x6033, d, a, b); break;
    case XOR:  RiscvOp(out, 0x4033, d, a, b); break;
    case NEG:  RiscvOp(out, 0x40000033, d, 0, a); break;
    case NOT:  RiscvOp(out, 0x4013, d, a, 4095); break;
    case SHL:  RiscvOp(out, 0x1033 | word, d, a, b); break;
    case LSHR: RiscvOp(out, 0x5033 | word, d, a, b); break;
    case ASHR: RiscvOp(out, 0x40005033 | word, d, a, b); break;
    case EQ:
    case NE:
        RiscvOp(out, 0x4033, d, a, b);
        if (kind == EQ) {
            RiscvOp(out, 0x3013, d, d, 1);
        } else {
            RiscvOp(out, 0x3033, d, 0, d);
        }
        break;
    case SLT:
    case ULT: RiscvOp(out, kind == SLT ? 0x2033 : 0x3033, d, a, b); break;
    case SLE:
    case ULE:
        RiscvOp(out, kind == SLE ? 0x2033 : 0x3033, d, b, a);
        RiscvOp(out, 0x4013, d, d, 1);
        break;
#if defined(__riscv_mul)
    case MUL:       RiscvOp(out, 0x02000033, d, a, b); break;
    case MUL_HIGH:  RiscvOp(out, 0x02003033, d, a, b); break;
    case SMUL_HIGH: RiscvOp(out, 0x02001033, d, a, b); break;
    case MUL_ADD:
        RiscvOp(out, 0x02000033, 5, a, b);
        RiscvOp(out, 0x33, d, 5, d);
        break;
#endif
#if defined(__riscv_div)
    case UDIV:
    case SDIV:
        /*
         * DIV returns all ones for a zero divisor. Compute the correction
         * before overwriting either input, testing only the active bits.
         */
        if (word) {
            RiscvOp(out, 0x1b, 6, b, 0);
            b = 6;
        }
        RiscvOp(out, 0x3033, 5, 0, b);
        RiscvOp(out, 0x40000033, 5, 0, 5);
        RiscvOp(out, (kind == UDIV ? 0x02005033 : 0x02004033) | word, d, a, b);
        RiscvOp(out, 0x7033, d, d, 5);
        break;
    case UREM:
    case SREM: RiscvOp(out, (kind == UREM ? 0x02007033 : 0x02006033) | word, d, a, b); break;
#endif
    default: return false;
    }
    if (narrow && (kPaired || !compare)) {
        Extend(out, dest, d, 32, false);
    }
    return true;
}

}

#endif

#endif
