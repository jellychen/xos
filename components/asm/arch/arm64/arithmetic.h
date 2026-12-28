/**
 * @file arithmetic.h
 * @brief Selects AArch64 integer operations with explicit width and overflow semantics.
 */

#ifndef XOS_ASM_ARCH_ARM64_ARITHMETIC_H
#define XOS_ASM_ARCH_ARM64_ARITHMETIC_H

#include "../buffer.h"

namespace XOS::ASM::Detail {

/**
 * @brief Emits a register operation using x14 and x15 as private temporaries.
 * @param out Borrowed native stream.
 * @param ins Validated instruction including any immediate shift count.
 * @param d Destination register, possibly one of the inputs.
 * @param a First source register.
 * @param b Second source register.
 * @return True when the complete operation was encoded.
 */
[[nodiscard]] inline bool
ArithmeticLeaf(Buffer& out, const Instruction& ins, unsigned d, unsigned a, unsigned b) noexcept {
    using enum Opcode;

    /*
     * W-register writes clear the upper half. Normalize the two parallel
     * integer opcode ranges so both widths share the same selection rules.
     */
    const auto     op     = ins.opcode_;
    const bool     narrow = op >= ADD32 && op <= FUNNEL_RIGHT32;
    const auto     kind   = narrow ? Opcode(unsigned(op) - unsigned(ADD32) + unsigned(ADD)) : op;
    const unsigned sf     = narrow ? 0 : 0x80000000u;
    const unsigned left = a << 5, right = b << 16;
    switch (kind) {
    case NEG:     out.Put(sf | 0x4b0003e0u | (a << 16) | d); break;
    case NOT:     out.Put(sf | 0x2a2003e0u | (a << 16) | d); break;
    case REVERSE: out.Put((narrow ? 0x5ac00800u : 0xdac00c00u) | left | d); break;
    case CLZ:     out.Put(sf | 0x5ac01000u | left | d); break;
    case CTZ:
        out.Put(sf | 0x5ac00000u | left | d);
        out.Put(sf | 0x5ac01000u | (d << 5) | d);
        break;
    case POPCOUNT:
        /*
         * FMOV clears the remaining vector bits, so the same eight-byte
         * reduction works for either width, including zero inputs.
         */
        out.Put((narrow ? 0x1e270000u : 0x9e670000u) | left);
        out.Put(0x0e205800u);
        out.Put(0x0e31b800u);
        out.Put(0x0e013c00u | d);
        break;
    case UREM:
    case SREM:
        /*
         * Division by zero produces a zero quotient. MSUB thus returns
         * the dividend unchanged, including signed minimum divided by zero.
         */
        out.Put(sf | (kind == UREM ? 0x1ac0080eu : 0x1ac00c0eu) | right | left);
        out.Put(sf | 0x1b0081c0u | right | (a << 10) | d);
        break;
    case ROTL:
        out.Put(0x4b0003eeu | right);
        out.Put(sf | 0x1ace2c00u | left | d);
        break;
    case MIN:
    case MAX:
        out.Put(sf | 0x6b00001fu | right | left);
        out.Put(sf | (kind == MIN ? 0x1a80b000u : 0x1a80c000u) | right | left | d);
        break;
    case FUNNEL_LEFT:
    case FUNNEL_RIGHT: {
        /*
         * EXTR takes the low word from its second operand. A zero
         * count always selects the original first operand in this IR.
         */
        const unsigned width     = narrow ? 32 : 64;
        const unsigned count     = unsigned(ins.value_) & (width - 1);
        const bool     leftShift = count && kind == FUNNEL_LEFT;
        const unsigned shift     = leftShift ? width - count : count;
        out.Put(
            (narrow ? 0x13800000u : 0x93c00000u) | ((leftShift ? b : a) << 16) | (shift << 10) |
            ((leftShift ? a : b) << 5) | d);
        break;
    }
    case ZEXT8:  out.Put(0x53001c00u | left | d); break;
    case ZEXT16: out.Put(0x53003c00u | left | d); break;
    case ZEXT32: out.Put(0x2a0003e0u | (a << 16) | d); break;
    case SEXT8:  out.Put(0x93401c00u | left | d); break;
    case SEXT16: out.Put(0x93403c00u | left | d); break;
    case SEXT32: out.Put(0x93407c00u | left | d); break;
    case SWAP16:
        out.Put(0x5ac00400u | left | d);
        out.Put(0x53003c00u | (d << 5) | d);
        break;
    case MUL_HIGH:  out.Put(0x9bc07c00u | right | left | d); break;
    case SMUL_HIGH: out.Put(0x9b407c00u | right | left | d); break;
    case MUL_ADD:
    case MUL_ADD32:
        out.Put((op == MUL_ADD ? 0x9b000000u : 0x1b000000u) | right | (d << 10) | left | d);
        break;
    case ADD_OVERFLOW:
    case SUB_OVERFLOW:
    case ADD_OVERFLOW32:
    case SUB_OVERFLOW32: {
        /*
         * CMN and CMP set V without materializing a dead arithmetic result.
         */
        const unsigned width = op >= ADD_OVERFLOW32 ? 0 : 0x80000000u;
        const unsigned base =
            op == ADD_OVERFLOW || op == ADD_OVERFLOW32 ? 0x2b00001fu : 0x6b00001fu;
        out.Put(width | base | right | left);
        out.Put(0x1a9f77e0u | d);
        break;
    }
    case MUL_OVERFLOW:
    case MUL_OVERFLOW32:
        /*
         * Compare the upper product with the sign extension of its lower
         * half. SMULL provides both halves for 32-bit multiplication.
         */
        if (op == MUL_OVERFLOW) {
            out.Put(0x9b407c0eu | right | left);
            out.Put(0x9b007c0fu | right | left);
            out.Put(0xeb8ffddfu);
        } else {
            out.Put(0x9b207c0eu | right | left);
            out.Put(0xeb2ec1dfu);
        }
        out.Put(0x1a9f07e0u | d);
        break;
    default: return false;
    }
    return true;
}

}

#endif
