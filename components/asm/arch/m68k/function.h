/**
 * @file function.h
 * @brief Emits native m68k calls with big-endian paired values and stack arguments.
 */

#ifndef XOS_ASM_ARCH_M68K_FUNCTION_H
#define XOS_ASM_ARCH_M68K_FUNCTION_H

#include "../buffer.h"
#include "../../operation.h"

namespace XOS::ASM::Detail {

/**
 * @brief Appends one Motorola instruction word or extension.
 * @param out Native stream.
 * @param bits Low word of the encoding.
 */
inline void Half(Buffer& out, unsigned bits) noexcept {
    out.Put(static_cast<std::uint16_t>(bits));
}

/**
 * @brief Appends a big-endian immediate.
 * @param out Native stream.
 * @param bits Low 32 bits of the operand.
 */
inline void Long(Buffer& out, Word bits) noexcept {
    Half(out, static_cast<unsigned>(bits >> 16));
    Half(out, static_cast<unsigned>(bits));
}

/**
 * @brief Transfers a stack fragment through a data register.
 * @param out Native stream.
 * @param reg Hardware register number.
 * @param offset Byte displacement from the stack pointer.
 * @param save True for a store.
 */
inline void Slot(Buffer& out, unsigned reg, unsigned offset, bool save = false) noexcept {
    Half(out, save ? 0x2f40 | reg : 0x202f | (reg << 9));
    Half(out, offset);
}

/**
 * @brief Initializes the local frame below the incoming return address.
 * @param out Native stream.
 */
inline void Enter(Buffer& out) noexcept {
    Half(out, 0x4fef);
    Half(out, 0xfd00);
    for (unsigned i = 0; i < 32; i += 4) {
        Slot(out, 0, 772 + i);
        Slot(out, 0, i, true);
    }
    Half(out, 0x7000);
    for (unsigned i = 32; i < 768; i += 4) {
        if (out.Used(i / 8)) {
            Slot(out, 0, i, true);
        }
    }
}

/**
 * @brief Lowers control flow and calls using the stack-based System V convention.
 * @param out Native stream.
 * @param ins Validated instruction.
 * @param target Branch target offset in bytes.
 */
inline void Emit(Buffer& out, const Instruction& ins, std::size_t target) noexcept {
    const auto     op     = ins.opcode_;
    const unsigned source = 8 * ins.left_;
    const unsigned dest   = 8 * ins.destination_;
    switch (op) {
    case Opcode::NOP:
    case Opcode::LABEL:  return;
    case Opcode::RETURN:
    case Opcode::TAIL_CALL:
        if (op == Opcode::TAIL_CALL) {
            Half(out, 0x206f);
            Half(out, 8 * ins.right_ + 4);
            for (unsigned i = 0; i < 32; i += 4) {
                Slot(out, 0, source + i);
                Slot(out, 0, 772 + i, true);
            }
        } else {
            Slot(out, 0, source);
            Slot(out, 1, source + 4);
        }
        Half(out, 0x4fef);
        Half(out, 768);
        Half(out, op == Opcode::TAIL_CALL ? 0x4ed0 : 0x4e75);
        return;
    case Opcode::JUMP:
    case Opcode::JUMP_ZERO:
    case Opcode::JUMP_NONZERO: {
        if (op != Opcode::JUMP) {
            Slot(out, 0, source);
            Slot(out, 1, source + 4);
            Half(out, 0x8081);
        }
        Half(out, op == Opcode::JUMP ? 0x6000 : op == Opcode::JUMP_ZERO ? 0x6700 : 0x6600);
        const auto delta = static_cast<std::int64_t>(target) - static_cast<std::int64_t>(out.size_);
        if (out.data_ && (delta < -32768 || delta >= 32768)) {
            out.valid_ = false;
        }
        Half(out, static_cast<unsigned>(delta));
        return;
    }
    case Opcode::MOVE:
    case Opcode::CONSTANT:
        for (unsigned i = 0; i < 8; i += 4) {
            if (op == Opcode::MOVE) {
                Slot(out, 0, source + i);
            } else {
                Half(out, 0x203c);
                Long(out, ins.value_ >> (32 - 8 * i));
            }
            Slot(out, 0, dest + i, true);
        }
        return;
    default:
        /*
         * Snapshot the register base before pushing arguments right to left.
         */
        Half(out, 0x200f);
        Half(out, 0x2f3c);
        Long(out, ins.value_);
        Half(out, 0x2f3c);
        Long(out, ins.value_ >> 32);
        Half(out, 0x2f3c);
        Long(out, Pack(ins));
        Half(out, 0x2f00);
        Half(out, 0x4eb9);
        Long(out, reinterpret_cast<Word>(Resolve(op)));
        Half(out, 0x4fef);
        Half(out, 16);
    }
}

}

#endif
