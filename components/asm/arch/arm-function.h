/**
 * @file arm-function.h
 * @brief Lowers paired word arguments to AAPCS32 in ARM or Thumb-2 state.
 */

#ifndef XOS_ASM_ARCH_AAPCS32_FUNCTION_H
#define XOS_ASM_ARCH_AAPCS32_FUNCTION_H

#include "buffer.h"
#include "../operation.h"

#if defined(XOS_ASM_ARCH_ARM_FUNCTION_H) || defined(XOS_ASM_ARCH_THUMB_FUNCTION_H)
namespace XOS::ASM::Detail {

/**
 * @brief Writes an ARM instruction or two Thumb halfwords in program order.
 * @param out Native stream.
 * @param arm A32 encoding.
 * @param thumb Thumb-2 encoding with the first halfword in the high bits.
 */
inline void ArmWord(Buffer& out, unsigned arm, unsigned thumb) noexcept {
    if constexpr (kThumb) {
        out.Put(static_cast<std::uint16_t>(thumb >> 16));
        out.Put(static_cast<std::uint16_t>(thumb));
    } else {
        out.Put(arm);
    }
}

/**
 * @brief Accesses a 32-bit portion of a stack slot.
 * @param out Native stream.
 * @param reg Physical register.
 * @param offset Stack offset in bytes.
 * @param save True for a store.
 */
inline void Fragment(Buffer& out, unsigned reg, unsigned offset, bool save = false) noexcept {
    const unsigned fields = (reg << 12) | offset;
    ArmWord(
        out,
        (save ? 0xe58d0000u : 0xe59d0000u) | fields,
        (save ? 0xf8cd0000u : 0xf8dd0000u) | fields);
}

/**
 * @brief Materializes an integer using MOVW and MOVT.
 * @param out Native stream.
 * @param reg Physical destination.
 * @param value Literal.
 */
inline void Literal(Buffer& out, unsigned reg, unsigned value) noexcept {
    for (unsigned high = 0; high < 2; ++high) {
        const unsigned bits = (value >> (16 * high)) & 65535;
        if (high && !bits) {
            break;
        }
        ArmWord(
            out,
            0xe3000000u | (high << 22) | ((bits & 0xf000) << 4) | (reg << 12) | (bits & 4095),
            0xf2400000u | (high << 23) | ((bits & 0xf000) << 4) | ((bits & 0x800) << 15) |
                ((bits & 0x700) << 4) | (reg << 8) | (bits & 255));
    }
}

/**
 * @brief Saves LR, preserves stack alignment and copies register and stack arguments.
 * @param out Native stream.
 */
inline void Enter(Buffer& out) noexcept {
    ArmWord(out, 0xe92d4010, 0xe92d4010);
    ArmWord(out, 0xe24ddc03, 0xf5ad7d40);
    for (unsigned i = 0; i < 4; ++i) {
        Fragment(out, i, 4 * i, true);
    }
    for (unsigned i = 0; i < 16; i += 4) {
        Fragment(out, 0, 776 + i);
        Fragment(out, 0, 16 + i, true);
    }
    Literal(out, 0, 0);
    for (unsigned i = 32; i < 768; i += 4) {
        if (out.Used(i / 8)) {
            Fragment(out, 0, i, true);
        }
    }
}

/**
 * @brief Generates a long PC-relative jump without literal pools.
 * @param out Native stream.
 * @param target Destination offset from the function base.
 */
inline void Jump(Buffer& out, std::size_t target) noexcept {
    /*
     * Keep MOVW and MOVT lengths invariant. Thumb uses a PC four bytes ahead.
     */
    const unsigned delta = static_cast<unsigned>(target - out.size_ - (kThumb ? 11 : 16));
    for (unsigned high = 0; high < 2; ++high) {
        const unsigned bits = (delta >> (16 * high)) & 65535;
        ArmWord(
            out,
            0xe300c000u | (high << 22) | ((bits & 0xf000) << 4) | (bits & 4095),
            0xf2400c00u | (high << 23) | ((bits & 0xf000) << 4) | ((bits & 0x800) << 15) |
                ((bits & 0x700) << 4) | (bits & 255));
    }
    ArmWord(out, 0xe08ff00cu, 0x44fc4760u);
}

/**
 * @brief Emits branch, result, constant and helper-call sequences.
 * @param out Native stream.
 * @param ins Validated instruction.
 * @param target Branch destination.
 */
inline void Emit(Buffer& out, const Instruction& ins, std::size_t target) noexcept {
    const auto     op = ins.opcode_;
    const unsigned a  = 8 * ins.left_;
    const unsigned d  = 8 * ins.destination_;
    switch (op) {
    case Opcode::NOP:
    case Opcode::LABEL:     return;
    case Opcode::JUMP:      Jump(out, target); return;
    case Opcode::JUMP_ZERO:
    case Opcode::JUMP_NONZERO:
        Fragment(out, 0, a);
        Fragment(out, 1, a + 4);
        ArmWord(out, 0xe1900001, 0xea500001);
        ArmWord(
            out,
            op == Opcode::JUMP_ZERO ? 0x1a000002u : 0x0a000002u,
            op == Opcode::JUMP_ZERO ? 0xd106bf00u : 0xd006bf00u);
        Jump(out, target);
        return;
    case Opcode::RETURN:
    case Opcode::TAIL_CALL:
        if (op == Opcode::TAIL_CALL) {
            Fragment(out, 12, 8 * ins.right_);
            for (unsigned i = 0; i < 16; i += 4) {
                Fragment(out, 0, a + 16 + i);
                Fragment(out, 0, 776 + i, true);
            }
            Fragment(out, 2, a + 8);
            Fragment(out, 3, a + 12);
        }
        Fragment(out, 0, a);
        Fragment(out, 1, a + 4);
        ArmWord(out, 0xe28ddc03, 0xf50d7d40);
        ArmWord(out, 0xe8bd4010, 0xe8bd4010);
        if (op == Opcode::TAIL_CALL) {
            ArmWord(out, 0xe12fff1c, 0x4760bf00);
        } else {
            ArmWord(out, 0xe12fff1e, 0x4770bf00);
        }
        return;
    case Opcode::CONSTANT:
    case Opcode::MOVE:
        for (unsigned i = 0; i < 8; i += 4) {
            if (op == Opcode::MOVE) {
                Fragment(out, 0, a + i);
            } else {
                Literal(out, 0, static_cast<unsigned>(ins.value_ >> (8 * i)));
            }
            Fragment(out, 0, d + i, true);
        }
        return;
    default:
        ArmWord(out, 0xe1a0000d, 0x4668bf00);
        Literal(out, 1, Pack(ins));
        Literal(out, 2, static_cast<unsigned>(ins.value_));
        Literal(out, 3, static_cast<unsigned>(ins.value_ >> 32));
        Literal(out, 12, static_cast<unsigned>(reinterpret_cast<Word>(Resolve(op))));
        ArmWord(out, 0xe12fff3c, 0x47e0bf00);
    }
}

}

#endif

#endif
