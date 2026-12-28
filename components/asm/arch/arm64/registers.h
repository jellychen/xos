/**
 * @file registers.h
 * @brief Encodes AArch64 register operations.
 */

#ifndef XOS_ASM_ARCH_ARM64_REGISTERS_H
#define XOS_ASM_ARCH_ARM64_REGISTERS_H

#include "../../opt/registers.h"
#include "../buffer.h"

namespace XOS::ASM::Detail {

/**
 * @brief Encode a four-lane operation without splitting a vector into its frame words.
 * @param out Borrowed buffer receiving native instruction bytes.
 * @param ins Validated instruction to lower.
 * @param d Destination register.
 * @param a Left input register.
 * @param b Right input register.
 * @return True when the complete operation fits the vector path.
 */
inline bool
VectorLeaf(Buffer& out, const Instruction& ins, unsigned d, unsigned a, unsigned b) noexcept {
    using enum Opcode;
    const auto     op   = ins.opcode_;
    const unsigned lane = unsigned(ins.value_ >> 16) << 19;
    unsigned       binary;
    switch (op) {
    case V_COPY:
        if (ins.left_ < 3) {
            /*
             * A pair of pinned argument words enters the vector bank.
             */
            out.Put(0x9e670000u | (a << 5) | d);
            out.Put(0x4e181c00u | ((a + 1) << 5) | d);
            return true;
        }
        [[fallthrough]];
    case V_INSERT:
        if (a != d) {
            out.Put(0x4ea01c00u | (a << 16) | (a << 5) | d);
        }
        if (op == V_INSERT) {
            out.Put(0x4e041c00u | lane | (b << 5) | d);
        }
        return true;
    case V_EXTRACT:        out.Put(0x0e043c00u | lane | (a << 5) | d); return true;
    case V_EXTRACT_SIGNED: out.Put(0x4e042c00u | lane | (a << 5) | d); return true;
    case V_EXTEND:         out.Put(0x2f20a400u | (a << 5) | d); return true;
    case V_EXTEND_SIGNED:  out.Put(0x0f20a400u | (a << 5) | d); return true;
    case V_SHUFFLE:
        /*
         * UMIN clamps each index to four before the multiply replicates
         * its byte offset. An invalid index becomes the out-of-table
         * offset 16 instead of wrapping back into a valid lane.
         */
        out.Put(0x4f000481u);
        out.Put(0x6ea16c00u | (b << 5));
        out.Put(0x4f00e481u);
        out.Put(0x4ea19c00u);

        /*
         * Combine each offset with 0x03020100. The TBL lookup now selects
         * four consecutive bytes or four zeros for the clamped index.
         */
        out.Put(0x4f002421u);
        out.Put(0x4f005441u);
        out.Put(0x4f007461u);
        out.Put(0x4ea11c00u);
        out.Put(0x4e000000u | (a << 5) | d);
        return true;
    case V_SIGN:
        /*
         * USHR isolates the four sign bits. USRA first packs adjacent
         * pairs, then combines the two pairs after XTN drops the gaps.
         * Returning the low W register clears the upper scalar word.
         */
        out.Put(0x6f210400u | (a << 5));
        out.Put(0x6f611400u);
        out.Put(0x0ea12800u);
        out.Put(0x6f621400u);
        out.Put(0x0e043c00u | d);
        return true;
    case V_LOAD: out.Put(0x3dc00000u | (a << 5) | d); return true;
    case V_STORE:
        if (ins.right_ < 3) {
            out.Put(0xa9000000u | ((b + 1) << 10) | (a << 5) | b);
        } else {
            out.Put(0x3d800000u | (a << 5) | b);
        }
        return true;
    case V_SPLAT: out.Put(0x4e040c00u | (a << 5) | d); return true;
    case V_ADD:   binary = 0x4ea08400; break;
    case V_SUB:   binary = 0x6ea08400; break;
    case V_MUL:   binary = 0x4ea09c00; break;
    case V_AND:   binary = 0x4e201c00; break;
    case V_OR:    binary = 0x4ea01c00; break;
    case V_XOR:   binary = 0x6e201c00; break;
    case V_FADD:  binary = 0x4e20d400; break;
    case V_FSUB:  binary = 0x4ea0d400; break;
    case V_FMUL:  binary = 0x6e20dc00; break;
    case V_FDIV:  binary = 0x6e20fc00; break;
    default:      return false;
    }
    out.Put(binary | (b << 16) | (a << 5) | d);
    return true;
}

/**
 * @brief Use v0..v2 as scalar temporaries. A W result clears the upper 32 bits.
 * @param out Borrowed buffer receiving native instruction bytes.
 * @param op Validated operation code.
 * @param d Destination register.
 * @param a Left input register.
 * @param b Right input register.
 * @return True when the operation has a direct scalar encoding.
 */
inline bool FloatLeaf(Buffer& out, Opcode op, unsigned d, unsigned a, unsigned b) noexcept {
    using enum Opcode;
    /*
     * Cross-format conversions have an input width independent of the
     * arithmetic opcode groups. Move only the requested bits back to a GPR.
     */
    if (op == F32_TO_F64 || op == F64_TO_F32) {
        const bool widen = op == F32_TO_F64;
        out.Put((widen ? 0x1e270000u : 0x9e670000u) | (a << 5));
        out.Put(widen ? 0x1e22c000u : 0x1e624000u);
        out.Put((widen ? 0x9e660000u : 0x1e260000u) | d);
        return true;
    }

    /*
     * Preserve NaN payloads by merging only the sign bit for COPYSIGN.
     * Use distinct scratch registers so the destination may alias either input.
     */
    const bool wide = op >= F64_ADD;
    if (op == F32_COPYSIGN || op == F64_COPYSIGN) {
        const unsigned eor = wide ? 0xca000000u : 0x4a000000u;
        out.Put(eor | (b << 16) | (a << 5) | 14);
        out.Put(wide ? 0x924101ceu : 0x120101ceu);
        out.Put(eor | (14u << 16) | (a << 5) | d);
        return true;
    }

    /*
     * The type field selects binary64. FMOV preserves all raw input bits.
     */
    const unsigned type      = wide ? 0x00400000u : 0;
    const unsigned toFloat   = wide ? 0x9e670000u : 0x1e270000u;
    const unsigned fromFloat = wide ? 0x9e660000u : 0x1e260000u;
    if ((op >= F32_EQ && op <= F32_UNORDERED) || (op >= F64_EQ && op <= F64_UNORDERED)) {
        /*
         * FCMP reports unordered as NZCV=0011. MI and LS therefore
         * implement ordered less-than and less-or-equal even with NaNs.
         */
        constexpr unsigned kConditions[] = {0, 1, 4, 9, 12, 10, 7, 6};
        const unsigned     index         = unsigned(op) - unsigned(wide ? F64_EQ : F32_EQ);
        out.Put(toFloat | (a << 5));
        out.Put(toFloat | (b << 5) | 1);
        out.Put(0x1e212000u | type);
        out.Put(0x1a9f07e0u | ((kConditions[index] ^ 1) << 12) | d);
        return true;
    }
    unsigned encoding;
    switch (op) {
    case F32_FROM_U64:
    case F64_FROM_U64: out.Put(0x9e230000u | type | (a << 5)); break;
    case F32_FROM_U32:
    case F64_FROM_U32: out.Put(0x1e230000u | type | (a << 5)); break;
    case F32_FROM_S64:
    case F64_FROM_S64: out.Put(0x9e220000u | type | (a << 5)); break;
    case F32_FROM_S32:
    case F64_FROM_S32: out.Put(0x1e220000u | type | (a << 5)); break;
    default:
        out.Put(toFloat | (a << 5));
        switch (op) {
        case F32_TO_U64:
        case F64_TO_U64: out.Put(0x9e390000u | type | d); return true;
        case F32_TO_U32:
        case F64_TO_U32: out.Put(0x1e390000u | type | d); return true;
        case F32_TO_S64:
        case F64_TO_S64: out.Put(0x9e380000u | type | d); return true;
        case F32_TO_S32:
        case F64_TO_S32: out.Put(0x1e380000u | type | d); return true;
        case F32_ADD:
        case F64_ADD:    encoding = 0x1e212800; break;
        case F32_SUB:
        case F64_SUB:    encoding = 0x1e213800; break;
        case F32_MUL:
        case F64_MUL:    encoding = 0x1e210800; break;
        case F32_DIV:
        case F64_DIV:    encoding = 0x1e211800; break;
        case F32_MIN:
        case F64_MIN:    encoding = 0x1e217800; break;
        case F32_MAX:
        case F64_MAX:    encoding = 0x1e216800; break;
        case F32_FMA:
        case F64_FMA:
            out.Put(toFloat | (d << 5) | 2u);
            encoding = 0x1f010800;
            break;
        case F32_NEG:
        case F64_NEG:  encoding = 0x1e214000; break;
        case F32_ABS:
        case F64_ABS:  encoding = 0x1e20c000; break;
        case F32_SQRT:
        case F64_SQRT: encoding = 0x1e21c000; break;
        default:       return false;
        }
        if (op <= F32_DIV || (op >= F64_ADD && op <= F64_DIV) || op == F32_FMA || op == F64_FMA ||
            op == F32_MIN || op == F64_MIN || op == F32_MAX || op == F64_MAX) {
            out.Put(toFloat | (b << 5) | 1u);
        }
        out.Put(encoding | type);
    }
    out.Put(fromFloat | d);
    return true;
}

}

#endif
