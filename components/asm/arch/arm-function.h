/**
 * @file arm-function.h
 * @brief Lowers paired word arguments to AAPCS32 in ARM or Thumb-2 state.
 */

#ifndef XOS_ASM_ARCH_AAPCS32_FUNCTION_H
#define XOS_ASM_ARCH_AAPCS32_FUNCTION_H

#include "integer.h"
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
        if (out.Used(i / 2)) {
            Fragment(out, i, 4 * i, true);
        }
    }
    for (unsigned i = 0; i < 16; i += 4) {
        if (!out.Used(2 + i / 8)) {
            continue;
        }
        Fragment(out, 0, 776 + i);
        Fragment(out, 0, 16 + i, true);
    }
    if (!out.NeedsZero()) {
        return;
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

#if defined(__ARM_NEON)

/**
 * @brief Transfers one 128-bit register via two naturally aligned stack words.
 * @param out Borrowed instruction stream.
 * @param first First D register in a volatile pair, either zero, two or four.
 * @param offset Byte offset from the base of the logical frame.
 * @param store True to write both halves back to the frame.
 */
inline void NeonSlot(Buffer& out, unsigned first, unsigned offset, bool store) noexcept {
    /*
     * VLDR and VSTR share their encoding across ARM and Thumb-2. Their
     * eight-bit displacement is measured in four-byte units.
     */
    for (unsigned i = 0; i < 2; ++i) {
        const unsigned word =
            (store ? 0xed8d0b00u : 0xed9d0b00u) | ((first + i) << 12) | (offset / 4 + i * 2);
        ArmWord(out, word, word);
    }
}

/**
 * @brief Lowers four-lane operations using volatile q0 and q1.
 * @param out Borrowed stream, unchanged when no encoding is available.
 * @param ins Validated vector operation.
 * @return True when all transfers and the operation have been emitted.
 */
[[nodiscard]] inline bool NeonVector(Buffer& out, const Instruction& ins) noexcept {
    using enum Opcode;

    /*
     * The lane encodings below assume exactly four 32-bit elements.
     */
    if ((ins.value_ & 65535) != VectorLayout(16, 4)) {
        return false;
    }
    const unsigned a = 8 * ins.left_, b = 8 * ins.right_, d = 8 * ins.destination_;
    const auto     op = ins.opcode_;
    if (op == V_LOAD || op == V_STORE) {
        /*
         * The external pointer may have byte alignment only. VLD1.8 and
         * VST1.8 carry no stronger alignment promise.
         */
        Fragment(out, 0, a);
        if (op == V_STORE) {
            if (out.vector_slot_ != ins.right_) {
                NeonSlot(out, 0, b, false);
            }
            out.vector_slot_ = 64;
            ArmWord(out, 0xf4000a0f, 0xf9000a0f);
            return true;
        }
        ArmWord(out, 0xf4200a0f, 0xf9200a0f);
    } else if (op == V_COPY) {
        NeonSlot(out, 0, a, false);
    } else if (op == V_SPLAT) {
        Fragment(out, 0, a);
        ArmWord(out, 0xeea00b10, 0xeea00b10);
    } else if (op == V_SIGN) {
        /*
         * Narrow the four sign bits to separate bytes, then fold the
         * seven-bit gaps in two steps. The upper scalar word is always zero.
         */
        NeonSlot(out, 0, a, false);
        ArmWord(out, 0xf3a10050, 0xffa10050);
        ArmWord(out, 0xf3b60200, 0xffb60200);
        ArmWord(out, 0xf3b20200, 0xffb20200);
        ArmWord(out, 0xee100b10, 0xee100b10);
        ArmWord(out, 0xe18003a0, 0xea4010d0);
        ArmWord(out, 0xe1800720, 0xea403090);
        ArmWord(out, 0xe200000f, 0xf000000f);
        Literal(out, 1, 0);
        Fragment(out, 0, d, true);
        Fragment(out, 1, d + 4, true);
        return true;
    } else if (op == V_SHUFFLE) {
        /*
         * Clamp unsigned indices to four before expanding each word to
         * four byte indices. VTBL returns zero for indices 16 through 19.
         * Keep d0 and d1 intact for both lookups, placing outputs in q2.
         */
        NeonSlot(out, 0, a, false);
        NeonSlot(out, 2, b, false);
        ArmWord(out, 0xf2804054, 0xef804054);
        ArmWord(out, 0xf3222654, 0xff222654);
        ArmWord(out, 0xf2804e54, 0xef804e54);
        ArmWord(out, 0xf2222954, 0xef222954);
        Literal(out, 0, 0x03020100);
        ArmWord(out, 0xeea40b10, 0xeea40b10);
        ArmWord(out, 0xf2222844, 0xef222844);
        ArmWord(out, 0xf3b04902, 0xffb04902);
        ArmWord(out, 0xf3b05903, 0xffb05903);
        NeonSlot(out, 4, d, true);
        return true;
    } else if (op == V_EXTRACT || op == V_EXTRACT_SIGNED) {
        /*
         * A scalar result occupies two words. Read its source before
         * touching either word, including when the destination aliases it.
         */
        Fragment(out, 0, a + 4 * unsigned(ins.value_ >> 16));
        if (op == V_EXTRACT_SIGNED) {
            ArmWord(out, 0xe1a01fc0, 0xea4f71e0);
        } else {
            Literal(out, 1, 0);
        }
        Fragment(out, 0, d, true);
        Fragment(out, 1, d + 4, true);
        return true;
    } else if (op == V_EXTEND || op == V_EXTEND_SIGNED) {
        /*
         * VMOVL consumes only d0. Widening the lower two lanes produces q0.
         */
        const unsigned load = 0xed9d0b00u | (a / 4);
        ArmWord(out, load, load);
        if (op == V_EXTEND) {
            ArmWord(out, 0xf3a00a10, 0xffa00a10);
        } else {
            ArmWord(out, 0xf2a00a10, 0xefa00a10);
        }
    } else if (op == V_INSERT) {
        /*
         * The upper lane bit selects the D register, the lower selects
         * the word within it. Both modes share the VMOV encoding.
         */
        const unsigned lane = unsigned(ins.value_ >> 16);
        const unsigned move = 0xee000b10u | ((lane >> 1) << 16) | ((lane & 1) << 21);
        NeonSlot(out, 0, a, false);
        Fragment(out, 0, b);
        ArmWord(out, move, move);
    } else if (op >= V_FADD && op <= V_FDIV) {
        /*
         * ARMv7 packed arithmetic flushes subnormals. Use scalar VFP on
         * the overlapping S registers to preserve the caller's FPSCR.
         * Each suffix selects s[i] as both left input and result, and
         * s[i + 4] as the right input.
         */
        constexpr unsigned kFloat[]  = {0xee300a02, 0xee300a42, 0xee200a02, 0xee800a02};
        constexpr unsigned kFields[] = {0, 0x4000a0, 0x11001, 0x4110a1};
        NeonSlot(out, 0, a, false);
        NeonSlot(out, 2, b, false);
        for (unsigned fields : kFields) {
            const unsigned word = kFloat[unsigned(op) - unsigned(V_FADD)] | fields;
            ArmWord(out, word, word);
        }
    } else if (op >= V_ADD && op <= V_XOR) {
        /*
         * Load both inputs before overwriting any intersecting frame slots.
         * The packed data-processing prefixes differ in Thumb state.
         */
        constexpr unsigned kArm[] = {
            0xf2200842, 0xf3200842, 0xf2200952, 0xf2000152, 0xf2200152, 0xf3000152};
        constexpr unsigned kThumbOps[] = {
            0xef200842, 0xff200842, 0xef200952, 0xef000152, 0xef200152, 0xff000152};
        const unsigned index = unsigned(op) - unsigned(V_ADD);
        NeonSlot(out, 0, a, false);
        NeonSlot(out, 2, b, false);
        ArmWord(out, kArm[index], kThumbOps[index]);
    } else {
        return false;
    }
    NeonSlot(out, 0, d, true);
    out.vector_slot_ = ins.destination_;
    return true;
}

#endif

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

    /*
     * Only an immediately adjacent vector store can reuse a packed result.
     * Labels, calls and other operations must invalidate it before emission.
     */
    if (op != Opcode::V_STORE || (ins.value_ & 65535) != VectorLayout(16, 4)) {
        out.vector_slot_ = 64;
    }
    switch (op) {
    case Opcode::NOP:
    case Opcode::LABEL: return;
    case Opcode::JUMP:  Jump(out, target); return;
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
#if defined(__ARM_NEON)
        if (op >= Opcode::V_COPY && NeonVector(out, ins)) {
            return;
        }
#endif
        if (PairedInteger(
                ins,
                false,
                0,
                1,
                [&](unsigned reg, unsigned offset, bool save) { Fragment(out, reg, offset, save); },
                [&](unsigned op, bool high) {
                    constexpr unsigned kArm[] = {
                        0xe0900001, 0xe0500001, 0xe0000001, 0xe1800001, 0xe0200001};
                    constexpr unsigned kThumbCodes[] = {
                        0xeb100001, 0xebb00001, 0xea000001, 0xea400001, 0xea800001};
                    if (high && op < 2) {
                        ArmWord(
                            out, op ? 0xe0c00001u : 0xe0a00001u, op ? 0xeb600001u : 0xeb400001u);
                    } else {
                        ArmWord(out, kArm[op], kThumbCodes[op]);
                    }
                },
                [&] { Literal(out, 0, 0); })) {
            return;
        }
        ArmWord(out, 0xe1a0000d, 0x4668bf00);
        Literal(out, 1, Pack(ins));
        Literal(out, 2, static_cast<unsigned>(ins.value_));
        Literal(out, 3, static_cast<unsigned>(ins.value_ >> 32));
        Literal(out, 12, static_cast<unsigned>(out.HelperAddress(op)));
        ArmWord(out, 0xe12fff3c, 0x47e0bf00);
    }
}

}

#endif

#endif
