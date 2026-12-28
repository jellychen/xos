/**
 * @file function.h
 * @brief Emits i386 cdecl functions with paired register results and aligned calls.
 */

#ifndef XOS_ASM_ARCH_X86_FUNCTION_H
#define XOS_ASM_ARCH_X86_FUNCTION_H

#include "../integer.h"
#include "../../operation.h"

namespace XOS::ASM::Detail {

/**
 * @brief Moves a 32-bit stack fragment through a volatile register.
 * @param out Instruction stream.
 * @param reg Register number.
 * @param offset Stack displacement in bytes.
 * @param save True for stores.
 */
inline void Fragment(Buffer& out, unsigned reg, unsigned offset, bool save = false) noexcept {
    out.Bytes(
        {static_cast<std::uint8_t>(save ? 0x89 : 0x8b),
         static_cast<std::uint8_t>(0x84 | (reg << 3)),
         0x24});
    out.Put(offset);
}

/**
 * @brief Reserves 768 bytes plus alignment and copies live incoming arguments.
 * @param out Instruction stream.
 */
inline void Enter(Buffer& out) noexcept {
    out.Bytes({0xf3, 0x0f, 0x1e, 0xfb, 0x81, 0xec});
    out.Put(780u);
    for (unsigned i = 0; i < 32; i += 4) {
        if (!out.Used(i / 8)) {
            continue;
        }
        Fragment(out, 0, 784 + i);
        Fragment(out, 0, i, true);
    }
    if (!out.NeedsZero()) {
        return;
    }
    out.Bytes({0x31, 0xc0});
    for (unsigned i = 32; i < 768; i += 4) {
        if (out.Used(i / 8)) {
            Fragment(out, 0, i, true);
        }
    }
}

/**
 * @brief Emits control transfers or cdecl helper calls without retaining IR pointers.
 * @param out Instruction stream.
 * @param ins Validated instruction.
 * @param target Destination for relative branches.
 */
inline void Emit(Buffer& out, const Instruction& ins, std::size_t target) noexcept {
    const auto     op = ins.opcode_;
    const unsigned a  = 8 * ins.left_;
    const unsigned d  = 8 * ins.destination_;
    switch (op) {
    case Opcode::NOP:
    case Opcode::LABEL: return;
    case Opcode::JUMP:
    case Opcode::JUMP_ZERO:
    case Opcode::JUMP_NONZERO:
        if (op == Opcode::JUMP) {
            out.Bytes({0xe9});
        } else {
            Fragment(out, 0, a);
            Fragment(out, 2, a + 4);
            out.Bytes(
                {0x09,
                 0xd0,
                 0x0f,
                 static_cast<std::uint8_t>(op == Opcode::JUMP_ZERO ? 0x84 : 0x85)});
        }
        out.Put(static_cast<unsigned>(target - out.size_ - 4));
        return;
    case Opcode::RETURN:
        Fragment(out, 0, a);
        Fragment(out, 2, a + 4);
        out.Bytes({0x81, 0xc4});
        out.Put(780u);
        out.Bytes({0xc3});
        return;
    case Opcode::TAIL_CALL:
        Fragment(out, 1, 8 * ins.right_);
        for (unsigned i = 0; i < 32; i += 4) {
            Fragment(out, 0, a + i);
            Fragment(out, 0, 784 + i, true);
        }
        out.Bytes({0x81, 0xc4});
        out.Put(780u);
        out.Bytes({0xff, 0xe1});
        return;
    case Opcode::CONSTANT:
        for (unsigned i = 0; i < 8; i += 4) {
            out.Bytes({0xb8});
            out.Put(static_cast<unsigned>(ins.value_ >> (8 * i)));
            Fragment(out, 0, d + i, true);
        }
        return;
    case Opcode::MOVE:
        for (unsigned i = 0; i < 8; i += 4) {
            Fragment(out, 0, a + i);
            Fragment(out, 0, d + i, true);
        }
        return;
    default:
        if (PairedInteger(
                ins,
                false,
                0,
                1,
                [&](unsigned reg, unsigned offset, bool save) { Fragment(out, reg, offset, save); },
                [&](unsigned op, bool high) {
                    constexpr std::uint8_t kOps[] = {0x01, 0x29, 0x21, 0x09, 0x31};
                    const auto             code   = high && op < 2 ? (op ? 0x19 : 0x11) : kOps[op];
                    out.Bytes({static_cast<std::uint8_t>(code), 0xc8});
                },
                [&] { out.Bytes({0x31, 0xc0}); })) {
            return;
        }

        /*
         * Push the two immediate halves, register indices and frame in reverse order.
         */
        out.Bytes({0x89, 0xe0, 0x68});
        out.Put(static_cast<unsigned>(ins.value_ >> 32));
        out.Bytes({0x68});
        out.Put(static_cast<unsigned>(ins.value_));
        out.Bytes({0x68});
        out.Put(Pack(ins));
        out.Bytes({0x50, 0xb8});
        out.Put(static_cast<unsigned>(out.HelperAddress(op)));
        out.Bytes({0xff, 0xd0, 0x83, 0xc4, 0x10});
    }
}

}

#endif
