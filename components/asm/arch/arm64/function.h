/**
 * @file function.h
 * @brief Lowers register functions to the AArch64 procedure call standard.
 */

#ifndef XOS_ASM_ARCH_ARM64_FUNCTION_H
#define XOS_ASM_ARCH_ARM64_FUNCTION_H

#include "../buffer.h"
#include "../../operation.h"

namespace XOS::ASM::Detail {

/**
 * @brief Saves FP and LR, spills live argument pairs and clears observable slots.
 * @param out Native instruction stream.
 */
inline void Enter(Buffer& out) noexcept {
    out.Put(0xd503245fu);
    out.Put(0xa9bf7bfdu);
    out.Put(0x910003fdu);
    out.Put(0xd10c03ffu);
    if (out.Used(0) || out.Used(1)) {
        out.Put(0xa90007e0u);
    }
    if (out.Used(2) || out.Used(3)) {
        out.Put(0xa9010fe2u);
    }

    /*
     * Unsigned STR offsets cover the entire frame without signed pair offset limits.
     */
    for (unsigned slot = 4; slot < 96; ++slot) {
        if (out.Used(slot)) {
            out.Put(0xf90003ffu | (slot << 10));
        }
    }
}

/**
 * @brief Materializes a constant in an integer register.
 * @param out Native stream.
 * @param reg Hardware register number.
 * @param value Full immediate bits.
 */
inline void Literal(Buffer& out, unsigned reg, Word value) noexcept {
    for (unsigned part = 0; part < 4; ++part) {
        /*
         * MOVZ clears all higher pieces. Only nonzero pieces need a MOVK.
         */
        const auto bits = static_cast<unsigned>((value >> (16 * part)) & 65535);
        if (!part || bits) {
            out.Put((part ? 0xf2800000u : 0xd2800000u) | (part << 21) | (bits << 5) | reg);
        }
    }
}

/**
 * @brief Loads a virtual register from its stack home.
 * @param out Native stream.
 * @param reg Hardware destination.
 * @param slot Virtual source.
 */
inline void ReadSlot(Buffer& out, unsigned reg, unsigned slot) noexcept {
    out.Put(0xf94003e0u | (slot << 10) | reg);
}

/**
 * @brief Emits direct arithmetic, control flow or a statically resolved helper call.
 * @param out Native stream.
 * @param ins Validated operation.
 * @param target Byte offset for a branch, zero on the layout pass.
 */
inline void Emit(Buffer& out, const Instruction& ins, std::size_t target) noexcept {
    /*
     * x9 and x10 are volatile temporaries. Register homes survive every call.
     */
    const auto op        = ins.opcode_;
    const auto left      = ins.left_;
    const auto right     = ins.right_;
    unsigned   binary    = 0;
    unsigned   access    = 0;
    unsigned   floating  = 0;
    unsigned   condition = 16;
    switch (op) {
    case Opcode::NOP:
    case Opcode::LABEL: return;
    case Opcode::JUMP_ZERO:
    case Opcode::JUMP_NONZERO:
        ReadSlot(out, 9, left);

        /*
         * Invert the condition to skip one long-range branch.
         */
        out.Put(op == Opcode::JUMP_ZERO ? 0xb5000049u : 0xb4000049u);
        [[fallthrough]];
    case Opcode::JUMP:
        out.Put(0x14000000u | (static_cast<unsigned>((target - out.size_) / 4) & 0x03ffffffu));
        return;
    case Opcode::RETURN:
    case Opcode::TAIL_CALL:
        ReadSlot(out, 0, left);
        if (op == Opcode::TAIL_CALL) {
            ReadSlot(out, 16, right);
            for (unsigned i = 1; i < 4; ++i) {
                ReadSlot(out, i, left + i);
            }
        }
        out.Put(0x910c03ffu);
        out.Put(0xa8c17bfdu);
        out.Put(op == Opcode::RETURN ? 0xd65f03c0u : 0xd61f0200u);
        return;
    case Opcode::CALL:
        ReadSlot(out, 16, right);
        for (unsigned i = 0; i < 4; ++i) {
            ReadSlot(out, i, left + i);
        }
        out.Put(0xd63f0200u);
        out.Put(0xf90003e0u | (unsigned{ins.destination_} << 10));
        return;
    case Opcode::SELECT:
        ReadSlot(out, 11, ins.destination_);
        ReadSlot(out, 9, left);
        ReadSlot(out, 10, right);

        /*
         * CMP x11, #0
         */
        out.Put(0xf100017fu);

        /*
         * CSEL x9, x9, x10, NE
         */
        out.Put(0x9a8a1129u);
        break;
    case Opcode::CONSTANT:  Literal(out, 9, ins.value_); break;
    case Opcode::MOVE:      ReadSlot(out, 9, left); break;
    case Opcode::ADD:       binary = 0x8b0a0129; break;
    case Opcode::SUB:       binary = 0xcb0a0129; break;
    case Opcode::MUL:       binary = 0x9b0a7d29; break;
    case Opcode::AND:       binary = 0x8a0a0129; break;
    case Opcode::OR:        binary = 0xaa0a0129; break;
    case Opcode::XOR:       binary = 0xca0a0129; break;
    case Opcode::SHL:       binary = 0x9aca2129; break;
    case Opcode::LSHR:      binary = 0x9aca2529; break;
    case Opcode::ASHR:      binary = 0x9aca2929; break;
    case Opcode::ROTR:      binary = 0x9aca2d29; break;
    case Opcode::ADD32:     binary = 0x0b0a0129; break;
    case Opcode::SUB32:     binary = 0x4b0a0129; break;
    case Opcode::MUL32:     binary = 0x1b0a7d29; break;
    case Opcode::AND32:     binary = 0x0a0a0129; break;
    case Opcode::OR32:      binary = 0x2a0a0129; break;
    case Opcode::XOR32:     binary = 0x4a0a0129; break;
    case Opcode::UDIV32:    binary = 0x1aca0929; break;
    case Opcode::SDIV32:    binary = 0x1aca0d29; break;
    case Opcode::SHL32:     binary = 0x1aca2129; break;
    case Opcode::LSHR32:    binary = 0x1aca2529; break;
    case Opcode::ASHR32:    binary = 0x1aca2929; break;
    case Opcode::ROTR32:    binary = 0x1aca2d29; break;
    case Opcode::UDIV:      binary = 0x9aca0929; break;
    case Opcode::SDIV:      binary = 0x9aca0d29; break;
    case Opcode::MUL_HIGH:  binary = 0x9bca7d29; break;
    case Opcode::SMUL_HIGH: binary = 0x9b4a7d29; break;
    case Opcode::LOAD8:     access = 0x39400129; break;
    case Opcode::LOAD16:    access = 0x79400129; break;
    case Opcode::LOAD32:    access = 0xb9400129; break;
    case Opcode::LOAD64:    access = 0xf9400129; break;
    case Opcode::LOAD_S8:   access = 0x39800129; break;
    case Opcode::LOAD_S16:  access = 0x79800129; break;
    case Opcode::LOAD_S32:  access = 0xb9800129; break;
    case Opcode::STORE8:    access = 0x3900012a; break;
    case Opcode::STORE16:   access = 0x7900012a; break;
    case Opcode::STORE32:   access = 0xb900012a; break;
    case Opcode::STORE64:   access = 0xf900012a; break;
    case Opcode::F32_ABS:
    case Opcode::F32_NEG:
    case Opcode::F64_ABS:
    case Opcode::F64_NEG:   {
        const bool wide = op == Opcode::F64_ABS || op == Opcode::F64_NEG;
        const bool neg  = op == Opcode::F32_NEG || op == Opcode::F64_NEG;
        out.Put(0xfd4003e0u | (unsigned{left} << 10));
        out.Put((neg ? 0x1e214000u : 0x1e20c000u) | (wide ? 0x400000u : 0));
        out.Put(wide ? 0x9e660009u : 0x1e260009u);
        break;
    }
    case Opcode::F32_ADD: floating = 0x1e212800; break;
    case Opcode::F64_ADD: floating = 0x1e612800; break;
    case Opcode::F32_SUB: floating = 0x1e213800; break;
    case Opcode::F64_SUB: floating = 0x1e613800; break;
    case Opcode::F32_MUL: floating = 0x1e210800; break;
    case Opcode::F64_MUL: floating = 0x1e610800; break;
    case Opcode::F32_DIV: floating = 0x1e211800; break;
    case Opcode::F64_DIV: floating = 0x1e611800; break;
    case Opcode::EQ32:
    case Opcode::EQ:      condition = 0; break;
    case Opcode::NE32:
    case Opcode::NE:      condition = 1; break;
    case Opcode::ULT32:
    case Opcode::ULT:     condition = 3; break;
    case Opcode::ULE32:
    case Opcode::ULE:     condition = 9; break;
    case Opcode::SLT32:
    case Opcode::SLT:     condition = 11; break;
    case Opcode::SLE32:
    case Opcode::SLE:     condition = 13; break;
    case Opcode::FENCE:   out.Put(0xd5033bbfu); return;
    default:
        out.Put(0x910003e0u);
        Literal(out, 1, Pack(ins));
        Literal(out, 2, ins.value_);
        Literal(out, 16, out.HelperAddress(op));
        out.Put(0xd63f0200u);
        return;
    }
    if (access) {
        /*
         * Form the displaced address in x9. A store consumes x10 without a result spill.
         */
        ReadSlot(out, 9, left);
        const unsigned scale  = access >> 30;
        const auto     offset = ins.value_ >> scale;
        if (offset <= 4095 && (offset << scale) == ins.value_) {
            access |= static_cast<unsigned>(offset) << 10;
        } else {
            Literal(out, 10, ins.value_);
            out.Put(0x8b0a0129u);
        }
        if ((access & 31) == 10) {
            ReadSlot(out, 10, right);
            out.Put(access);
            return;
        }
        out.Put(access);
    }
    if (floating) {
        /*
         * Use scalar FP instructions. FMOV to a W register clears unused upper bits.
         */
        out.Put(0xfd4003e0u | (unsigned{left} << 10));
        out.Put(0xfd4003e1u | (unsigned{right} << 10));
        out.Put(floating);
        out.Put((floating & 0x400000) ? 0x9e660009u : 0x1e260009u);
    }
    if (condition != 16) {
        ReadSlot(out, 9, left);
        ReadSlot(out, 10, right);
        out.Put(op >= Opcode::EQ32 ? 0x6b0a013fu : 0xeb0a013fu);
        out.Put(0x9a9f07e9u | ((condition ^ 1) << 12));
    }
    if (binary) {
        ReadSlot(out, 9, left);
        ReadSlot(out, 10, right);
        out.Put(binary);
    }
    out.Put(0xf90003e9u | (unsigned{ins.destination_} << 10));
}

}

#endif
