/**
 * @file function.h
 * @brief Emits native AMD64 functions for System V and Windows x64.
 */

#ifndef XOS_ASM_ARCH_X86_64_FUNCTION_H
#define XOS_ASM_ARCH_X86_64_FUNCTION_H

#include "../buffer.h"
#include "../../operation.h"

namespace XOS::ASM::Detail {

/**
 * @brief Incoming argument registers and mandatory outgoing call area.
 */
#if defined(_WIN32) || defined(__CYGWIN__)
inline constexpr unsigned kArguments[] = {1, 2, 8, 9};
inline constexpr unsigned kHome        = 32;
#else
inline constexpr unsigned kArguments[] = {7, 6, 2, 1};
inline constexpr unsigned kHome        = 0;
#endif

/**
 * @brief Encodes a load or store with a fixed stack displacement.
 * @param out Native stream.
 * @param reg Physical register.
 * @param slot Register home.
 * @param store True to save the physical register.
 */
inline void AccessSlot(Buffer& out, unsigned reg, unsigned slot, bool store = false) noexcept {
    out.Put(static_cast<std::uint8_t>(reg >= 8 ? 0x4c : 0x48));
    out.Put(static_cast<std::uint8_t>(store ? 0x89 : 0x8b));
    out.Put(static_cast<std::uint8_t>(0x84 | ((reg & 7) << 3)));
    out.Put(std::uint8_t{0x24});
    out.Put(kHome + slot * 8);
}

/**
 * @brief Establishes aligned stack storage and preserves incoming arguments.
 * @param out Native instruction stream.
 */
inline void Enter(Buffer& out) noexcept {
    out.Bytes({0xf3, 0x0f, 0x1e, 0xfa, 0x48, 0x81, 0xec});
    out.Put(kHome + 776);
    for (unsigned i = 0; i < 4; ++i) {
        if (out.Used(i)) {
            AccessSlot(out, kArguments[i], i, true);
        }
    }
    if (!out.NeedsZero()) {
        return;
    }

    /*
     * Zero the remaining slots with a volatile XMM register.
     */
    out.Bytes({0x66, 0x0f, 0xef, 0xc0});
    for (unsigned i = 4; i < 96; i += 2) {
        if (!out.Used(i) && !out.Used(i + 1)) {
            continue;
        }
        out.Bytes({0x0f, 0x29, 0x84, 0x24});
        out.Put(kHome + i * 8);
    }
}

/**
 * @brief Encodes a register immediate without sign extension.
 * @param out Native instruction stream.
 * @param reg Hardware register.
 * @param value Full immediate.
 */
inline void Literal(Buffer& out, unsigned reg, Word value) noexcept {
    out.Put(static_cast<std::uint8_t>(reg >= 8 ? 0x49 : 0x48));
    out.Put(static_cast<std::uint8_t>(0xb8 + (reg & 7)));
    out.Put(value);
}

/**
 * @brief Computes the base plus byte displacement in RAX.
 * @param out Native stream.
 * @param ins Memory instruction.
 */
inline void Address(Buffer& out, const Instruction& ins) noexcept {
    AccessSlot(out, 0, ins.left_);
    if (ins.value_) {
        Literal(out, 1, ins.value_);
        out.Bytes({0x48, 0x01, 0xc8});
    }
}

/**
 * @brief Lowers arithmetic, calls and branches with fixed-width relative offsets.
 * @param out Native stream.
 * @param ins Validated instruction.
 * @param target Branch destination offset, zero during layout.
 */
inline void Emit(Buffer& out, const Instruction& ins, std::size_t target) noexcept {
    /*
     * Volatile RAX and RCX hold operands between loads and the final spill.
     */
    const auto   op        = ins.opcode_;
    const auto   left      = ins.left_;
    const auto   right     = ins.right_;
    std::uint8_t binary    = 0;
    std::uint8_t floating  = 0;
    std::uint8_t condition = 0;
    switch (op) {
    case Opcode::NOP:
    case Opcode::LABEL: return;
    case Opcode::JUMP:
    case Opcode::JUMP_ZERO:
    case Opcode::JUMP_NONZERO:
        if (op == Opcode::JUMP) {
            out.Bytes({0xe9});
        } else {
            AccessSlot(out, 0, left);
            out.Bytes({0x48, 0x85, 0xc0, 0x0f});
            out.Put(static_cast<std::uint8_t>(op == Opcode::JUMP_ZERO ? 0x84 : 0x85));
        }
        out.Put(static_cast<std::uint32_t>(target - out.size_ - 4));
        return;
    case Opcode::RETURN:
    case Opcode::TAIL_CALL:
    case Opcode::CALL:
        if (op == Opcode::RETURN) {
            AccessSlot(out, 0, left);
        } else {
            AccessSlot(out, 0, right);
            for (unsigned i = 0; i < 4; ++i) {
                AccessSlot(out, kArguments[i], left + i);
            }
        }
        if (op == Opcode::CALL) {
            out.Bytes({0xff, 0xd0});
            break;
        }
        out.Bytes({0x48, 0x81, 0xc4});
        out.Put(kHome + 776);
        if (op == Opcode::RETURN) {
            out.Bytes({0xc3});
        } else {
            out.Bytes({0xff, 0xe0});
        }
        return;
    case Opcode::CONSTANT: Literal(out, 0, ins.value_); break;
    case Opcode::MOVE:     AccessSlot(out, 0, left); break;
    case Opcode::ADD:
    case Opcode::ADD32:    binary = 0x01; break;
    case Opcode::SUB:
    case Opcode::SUB32:    binary = 0x29; break;
    case Opcode::AND:
    case Opcode::AND32:    binary = 0x21; break;
    case Opcode::OR:
    case Opcode::OR32:     binary = 0x09; break;
    case Opcode::XOR:
    case Opcode::XOR32:    binary = 0x31; break;
    case Opcode::MUL:
    case Opcode::MUL32:    binary = 0xaf; break;
    case Opcode::LOAD8:
        Address(out, ins);
        out.Bytes({0x0f, 0xb6, 0x00});
        break;
    case Opcode::LOAD16:
        Address(out, ins);
        out.Bytes({0x0f, 0xb7, 0x00});
        break;
    case Opcode::LOAD32:
        Address(out, ins);
        out.Bytes({0x8b, 0x00});
        break;
    case Opcode::LOAD64:
        Address(out, ins);
        out.Bytes({0x48, 0x8b, 0x00});
        break;
    case Opcode::LOAD_S8:
        Address(out, ins);
        out.Bytes({0x48, 0x0f, 0xbe, 0x00});
        break;
    case Opcode::LOAD_S16:
        Address(out, ins);
        out.Bytes({0x48, 0x0f, 0xbf, 0x00});
        break;
    case Opcode::LOAD_S32:
        Address(out, ins);
        out.Bytes({0x48, 0x63, 0x00});
        break;
    case Opcode::STORE8:
        Address(out, ins);
        AccessSlot(out, 1, right);
        out.Bytes({0x88, 0x08});
        return;
    case Opcode::STORE16:
        Address(out, ins);
        AccessSlot(out, 1, right);
        out.Bytes({0x66, 0x89, 0x08});
        return;
    case Opcode::STORE32:
        Address(out, ins);
        AccessSlot(out, 1, right);
        out.Bytes({0x89, 0x08});
        return;
    case Opcode::STORE64:
        Address(out, ins);
        AccessSlot(out, 1, right);
        out.Bytes({0x48, 0x89, 0x08});
        return;
    case Opcode::F32_ADD:
    case Opcode::F64_ADD: floating = 0x58; break;
    case Opcode::F32_SUB:
    case Opcode::F64_SUB: floating = 0x5c; break;
    case Opcode::F32_MUL:
    case Opcode::F64_MUL: floating = 0x59; break;
    case Opcode::F32_DIV:
    case Opcode::F64_DIV: floating = 0x5e; break;
    case Opcode::EQ:      condition = 0x94; break;
    case Opcode::NE:      condition = 0x95; break;
    case Opcode::ULT:     condition = 0x92; break;
    case Opcode::ULE:     condition = 0x96; break;
    case Opcode::SLT:     condition = 0x9c; break;
    case Opcode::SLE:     condition = 0x9e; break;
    case Opcode::FENCE:   out.Bytes({0x0f, 0xae, 0xf0}); return;
    default:
        /*
         * Pass the register bank, packed indices and literal using the native ABI.
         */
        out.Bytes({0x48, 0x8d});
        out.Put(static_cast<std::uint8_t>(0x44 | (kArguments[0] << 3)));
        out.Bytes({0x24, static_cast<std::uint8_t>(kHome)});
        Literal(out, kArguments[1], Pack(ins));
        Literal(out, kArguments[2], ins.value_);
        Literal(out, 0, out.HelperAddress(op));
        out.Bytes({0xff, 0xd0});
        return;
    }
    if (condition) {
        AccessSlot(out, 0, left);
        AccessSlot(out, 1, right);
        out.Bytes({0x48, 0x39, 0xc8, 0x0f, condition, 0xc0, 0x0f, 0xb6, 0xc0});
    }
    if (floating) {
        /*
         * MOVSS or MOVSD plus a memory operand keeps the operation in XMM0.
         */
        const auto prefix = static_cast<std::uint8_t>(op < Opcode::F64_ADD ? 0xf3 : 0xf2);
        out.Bytes({prefix, 0x0f, 0x10, 0x84, 0x24});
        out.Put(kHome + 8u * left);
        out.Bytes({prefix, 0x0f, floating, 0x84, 0x24});
        out.Put(kHome + 8u * right);
        if (prefix == 0xf3) {
            out.Bytes({0x66, 0x0f, 0x7e, 0xc0});
        } else {
            out.Bytes({0x66, 0x48, 0x0f, 0x7e, 0xc0});
        }
    }
    if (binary) {
        AccessSlot(out, 0, left);
        AccessSlot(out, 1, right);
        if (op < Opcode::ADD32) {
            out.Bytes({0x48});
        }
        if (binary == 0xaf) {
            out.Bytes({0x0f, 0xaf, 0xc1});
        } else {
            out.Bytes({binary, 0xc8});
        }
    }
    AccessSlot(out, 0, ins.destination_, true);
}

}

#endif
