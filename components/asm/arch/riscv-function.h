/**
 * @file riscv-function.h
 * @brief Emits RV32 and RV64 integer ABI frames, branches and direct helper calls.
 */

#ifndef XOS_ASM_ARCH_RISCV_FUNCTION_H
#define XOS_ASM_ARCH_RISCV_FUNCTION_H

#include "integer.h"
#include "lane-vector.h"
#include "../operation.h"

#if defined(XOS_ASM_ARCH_RISCV32_FUNCTION_H) || defined(XOS_ASM_ARCH_RISCV64_FUNCTION_H)
namespace XOS::ASM::Detail {

/**
 * @brief Writes an XLEN load or store relative to the aligned stack frame.
 * @param out Native stream.
 * @param reg Physical register.
 * @param offset Unsigned byte displacement below 2048.
 * @param store True for stores.
 */
inline void Stack(Buffer& out, unsigned reg, unsigned offset, bool store = false) noexcept {
    /*
     * Immediate fields are contiguous for loads and split for stores.
     */
    constexpr unsigned kBase = 0x10000 | (kXlen == 8 ? 0x3000 : 0x2000);
    if (store) {
        out.Put(kBase | 0x23 | (reg << 20) | ((offset & 31) << 7) | ((offset >> 5) << 25));
    } else {
        out.Put(kBase | 3 | (reg << 7) | (offset << 20));
    }
}

/**
 * @brief Saves ra and live arguments and initializes the requested register homes.
 * @param out Native instruction stream.
 */
inline void Enter(Buffer& out) noexcept {
    out.Put(0xcf010113u);
    Stack(out, 1, 768, true);
    for (unsigned i = 0; i < 768; i += kXlen) {
        /*
         * Both halves of an RV32 home share the same logical eight-byte slot.
         */
        if (out.Used(i / 8)) {
            Stack(out, i < 32 ? 10 + i / kXlen : 0, i, true);
        }
    }
}

/**
 * @brief Materializes an XLEN constant without a separate literal pool.
 * @param out Native stream.
 * @param reg Hardware destination.
 * @param value Unsigned literal.
 */
inline void Literal(Buffer& out, unsigned reg, Word value) noexcept {
    /*
     * Use unsigned 11-bit pieces to avoid sign-extension adjustments.
     */
    if (value >= 2048) {
        Literal(out, reg, value >> 11);
        out.Put(0x00b01013u | (reg << 7) | (reg << 15));
    }
    out.Put(
        0x13u | (reg << 7) | ((value >= 2048 ? reg : 0) << 15) |
        (static_cast<unsigned>(value & 2047) << 20));
}

/**
 * @brief Emits a fixed length PC-relative jump through t0.
 * @param out Native stream.
 * @param target Byte offset from the beginning of the function.
 */
inline void Jump(Buffer& out, std::size_t target) noexcept {
    /*
     * JALR sign extends the low twelve bits, so round the high part up at bit eleven.
     */
    const auto delta = static_cast<unsigned>(target - out.size_);
    out.Put(((delta + 2048) & 0xfffff000u) | 0x297u);
    out.Put((delta << 20) | 0x28067u);
}

/**
 * @brief Lowers a register instruction using paired argument registers on RV32.
 * @param out Native stream.
 * @param ins Validated register instruction.
 * @param target Branch destination in bytes.
 */
inline void Emit(Buffer& out, const Instruction& ins, std::size_t target) noexcept {
    /*
     * Offsets are independent of XLEN because each logical value occupies eight bytes.
     */
    const auto     op          = ins.opcode_;
    const unsigned left        = 8 * ins.left_;
    const unsigned right       = 8 * ins.right_;
    const unsigned destination = 8 * ins.destination_;
    switch (op) {
    case Opcode::NOP:
    case Opcode::LABEL: return;
    case Opcode::JUMP:  Jump(out, target); return;
    case Opcode::JUMP_ZERO:
    case Opcode::JUMP_NONZERO:
        Stack(out, 5, left);
        if constexpr (kXlen == 4) {
            Stack(out, 6, left + 4);
            out.Put(0x0062e2b3u);
        }
        out.Put(op == Opcode::JUMP_ZERO ? 0x29663u : 0x28663u);
        Jump(out, target);
        return;
    case Opcode::RETURN:
    case Opcode::TAIL_CALL:
    case Opcode::CALL:
        if (op != Opcode::RETURN) {
            Stack(out, 5, right);
        }
        for (unsigned i = 0; i < (op == Opcode::RETURN ? 8u : 32u); i += kXlen) {
            Stack(out, 10 + i / kXlen, left + i);
        }
        if (op == Opcode::CALL) {
            out.Put(0x280e7u);
            for (unsigned i = 0; i < 8; i += kXlen) {
                Stack(out, 10 + i / kXlen, destination + i, true);
            }
            return;
        }
        Stack(out, 1, 768);
        out.Put(0x31010113u);
        out.Put(op == Opcode::RETURN ? 0x8067u : 0x28067u);
        return;
    case Opcode::CONSTANT:
        Literal(out, 5, ins.value_);
        Stack(out, 5, destination, true);
        if constexpr (kXlen == 4) {
            Literal(out, 5, ins.value_ >> 32);
            Stack(out, 5, destination + 4, true);
        }
        return;
    case Opcode::MOVE:
        for (unsigned i = 0; i < 8; i += kXlen) {
            Stack(out, 5, left + i);
            Stack(out, 5, destination + i, true);
        }
        return;
    case Opcode::FENCE: out.Put(0x0330000fu); return;
    default:            break;
    }

    /*
     * The base ISA has no hardware multiply requirement.
     */
    constexpr unsigned kOps[] = {0x006282b3, 0x406282b3, 0x0062f2b3, 0x0062e2b3, 0x0062c2b3};
    if constexpr (kXlen == 8) {
        const auto index = IntegerOp(op);
        if (index < 5) {
            Stack(out, 5, left);
            Stack(out, 6, right);
            out.Put(kOps[index]);
            if (op >= Opcode::ADD32) {
                /*
                 * SLLI t0,t0,32
                 */
                out.Put(0x02029293u);

                /*
                 * SRLI t0,t0,32
                 */
                out.Put(0x0202d293u);
            }
            Stack(out, 5, destination, true);
            return;
        }
    } else if (PairedInteger(
                   ins,
                   false,
                   5,
                   6,
                   [&](unsigned reg, unsigned offset, bool save) { Stack(out, reg, offset, save); },
                   [&](unsigned index, bool high) {
                       /*
                        * Keep the low-word carry or borrow in t2 across stack transfers.
                        */
                       if (!high && index == 1) {
                           out.Put(0x0062b3b3u);
                       }
                       out.Put(kOps[index]);
                       if (!high && index == 0) {
                           out.Put(0x0062b3b3u);
                       } else if (high && index < 2) {
                           out.Put(index == 0 ? 0x007282b3u : 0x407282b3u);
                       }
                   },
                   [&] { out.Put(0x00000293u); })) {
        return;
    }

    /*
     * The immediate uses a2 on RV64 and the a2,a3 pair on RV32.
     */
    if (op >= Opcode::V_COPY && Lane::Emit(out, ins)) {
        return;
    }
    out.Put(0x10513u);
    Literal(out, 11, Pack(ins));
    Literal(out, 12, ins.value_);
    if constexpr (kXlen == 4) {
        Literal(out, 13, ins.value_ >> 32);
    }
    Literal(out, 5, out.HelperAddress(op));
    out.Put(0x280e7u);
}

}

#endif

#endif
