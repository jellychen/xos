/**
 * @file lane-vector.h
 * @brief Legalizes four-word vectors on baseline RISC-V, PowerPC and SPARC targets.
 */

#ifndef XOS_ASM_ARCH_LANE_VECTOR_H
#define XOS_ASM_ARCH_LANE_VECTOR_H

#include "buffer.h"

#if defined(XOS_ASM_ARCH_RISCV32_FUNCTION_H) || defined(XOS_ASM_ARCH_RISCV64_FUNCTION_H) ||       \
    (defined(XOS_ASM_ARCH_POWERPC32_FUNCTION_H) || defined(XOS_ASM_ARCH_POWERPC64_FUNCTION_H)) || \
    defined(XOS_ASM_ARCH_SPARC32_FUNCTION_H) || defined(XOS_ASM_ARCH_SPARC64_FUNCTION_H)

namespace XOS::ASM::Detail::Lane {

/**
 * @brief ABI base register, physical frame displacement, first volatile argument and low word
 * offset.
 */
#if defined(XOS_ASM_ARCH_RISCV_FUNCTION_H)
constexpr unsigned kStack = 2, kBase = 0, kFirst = 10, kLow = 0;
#elif (defined(XOS_ASM_ARCH_POWERPC32_FUNCTION_H) || defined(XOS_ASM_ARCH_POWERPC64_FUNCTION_H))
constexpr unsigned kStack = 1, kBase = 112, kFirst = 3, kLow = kBig ? 4 : 0;
#else
constexpr unsigned kStack = 14, kBase = kWidth == 8 ? 2223 : 96, kFirst = 8, kLow = 4;
#endif

/**
 * @brief Emits a naturally aligned single-lane memory operation.
 * @param out Borrowed code buffer.
 * @param reg Integer or floating register index.
 * @param base Physical address register.
 * @param offset Unsigned displacement in bytes, including any ABI stack bias.
 * @param store True for a write.
 * @param floating True for a floating-point transfer.
 */
inline void Access(
    Buffer&  out,
    unsigned reg,
    unsigned base,
    unsigned offset,
    bool     store,
    bool     floating = false) noexcept {
#if defined(XOS_ASM_ARCH_RISCV_FUNCTION_H)
    /*
     * The S format splits the offset above and below the register fields.
     */
    const unsigned code = (base << 15) | 0x2000u | (floating ? 4 : 0);
    if (store) {
        out.Put(code | 0x23u | (reg << 20) | ((offset & 31) << 7) | ((offset >> 5) << 25));
    } else {
        out.Put(code | 3u | (reg << 7) | (offset << 20));
    }
#elif (defined(XOS_ASM_ARCH_POWERPC32_FUNCTION_H) || defined(XOS_ASM_ARCH_POWERPC64_FUNCTION_H))
    const unsigned code = floating ? 0xc0000000u : 0x80000000u;
    out.Put(code | (store ? 0x10000000u : 0) | (reg << 21) | (base << 16) | offset);
#else
    const unsigned code = floating ? 0xc1002000u : 0xc0002000u;
    out.Put(code | (store ? 0x00200000u : 0) | (reg << 25) | (base << 14) | offset);
#endif
}

/**
 * @brief Copies a group between byte-addressable memory and an aligned frame.
 * @param out Borrowed instruction buffer.
 * @param pointer Stack displacement of the external pointer.
 * @param home Stack displacement of the vector group.
 * @param store True when the destination is external.
 * @details Both paths use the first argument as source and the second as
 * destination. A short byte loop avoids alignment traps. The common aligned
 * path needs four direct loads and four stores, with no indirect call.
 */
inline void Transfer(Buffer& out, unsigned pointer, unsigned home, bool store) noexcept {
    const unsigned memory = kFirst + store;
    const unsigned frame  = kFirst + !store;
#if defined(XOS_ASM_ARCH_RISCV_FUNCTION_H)
    /*
     * Branch over the byte loop when the external address is word aligned.
     * The final jump skips the eight aligned transfers.
     */
    out.Put((kXlen == 8 ? 0x13003u : 0x12003u) | (memory << 7) | (pointer << 20));
    out.Put(0x10013u | (frame << 7) | (home << 20));
    out.Put(0x00307693u | (memory << 15));
    out.Put(0x02068063u);
    out.Put(0x01050613u);
    out.Put(0x00054683u);
    out.Put(0x00d58023u);
    out.Put(0x00150513u);
    out.Put(0x00158593u);
    out.Put(0xfea618e3u);
    out.Put(0x0240006fu);
#elif (defined(XOS_ASM_ARCH_POWERPC32_FUNCTION_H) || defined(XOS_ASM_ARCH_POWERPC64_FUNCTION_H))
    /*
     * CTR is volatile in a frame function. The byte loop counts down
     * independently of the caller's condition register.
     */
    out.Put(0x80010000u | (memory << 21) | (pointer + 4));
    out.Put(0x38010000u | (frame << 21) | home);
    out.Put(0x70050003u | (memory << 21));
    out.Put(0x41820024u);
    out.Put(0x38a00010u);
    out.Put(0x7ca903a6u);
    out.Put(0x88a30000u);
    out.Put(0x98a40000u);
    out.Put(0x38630001u);
    out.Put(0x38840001u);
    out.Put(0x4200fff0u);
    out.Put(0x48000024u);
#else
    /*
     * The first delay slot computes the end pointer. The loop branch
     * advances the destination in its delay slot. BA,A annuls the next load.
     */
    out.Put(
        (kWidth == 8 ? 0xc05ba000u : 0xc003a000u) | (memory << 25) |
        (pointer + (kWidth == 4 ? 4 : 0)));
    out.Put(0x8003a000u | (frame << 25) | home);
    out.Put(0x80882003u | (memory << 14));
    out.Put(0x02800009u);
    out.Put(0x94022010u);
    out.Put(0xd60a0000u);
    out.Put(0xd62a4000u);
    out.Put(0x90022001u);
    out.Put(0x80a2000au);
    out.Put(0x12bffffcu);
    out.Put(0x92026001u);
    out.Put(0x30800009u);
#endif
    for (unsigned i = 0; i < 16; i += 4) {
        Access(out, kFirst + 2, kFirst, i, false);
        Access(out, kFirst + 2, kFirst + 1, i, true);
    }
}

/**
 * @brief Selects an in-place operation on one lane and a fixed right operand.
 * @param op Integer or floating vector opcode.
 * @param lane Lane index from zero through three.
 * @return Encoded instruction, or zero when the ISA extension is unavailable.
 */
[[nodiscard]] constexpr unsigned Arithmetic(Opcode op, unsigned lane) noexcept {
    using enum Opcode;
    const unsigned reg = kFirst + lane;
#if defined(XOS_ASM_ARCH_RISCV_FUNCTION_H)
    /*
     * RV64 may compute a wider result because SW discards the upper half.
     * Reserve a4 for the right operand and ft4 for its floating equivalent.
     */
#if !defined(__riscv_mul)
    if (op == V_MUL) {
        return 0;
    }
#endif
    constexpr unsigned kOps[] = {0x33, 0x40000033, 0x02000033, 0x7033, 0x6033, 0x4033};
    if (op >= V_ADD && op <= V_XOR) {
        return kOps[unsigned(op) - unsigned(V_ADD)] | (14u << 20) | (reg << 15) | (reg << 7);
    }
#if defined(__riscv_flen) && __riscv_flen >= 32
    if (op >= V_FADD && op <= V_FDIV) {
        return 0x00407053u | ((unsigned(op) - unsigned(V_FADD)) << 27) | (lane << 15) | (lane << 7);
    }
#endif
#elif (defined(XOS_ASM_ARCH_POWERPC32_FUNCTION_H) || defined(XOS_ASM_ARCH_POWERPC64_FUNCTION_H))
    /*
     * SUBF takes the subtrahend first. The bitwise forms use the same
     * register for the first input and destination.
     */
    constexpr unsigned kOps[] = {0x7c003a14, 0, 0x7c0039d6, 0x7c003838, 0x7c003b78, 0x7c003a78};
    if (op == V_SUB) {
        return 0x7c070050u | (reg << 21) | (reg << 11);
    }
    if (op >= V_ADD && op <= V_XOR) {
        return kOps[unsigned(op) - unsigned(V_ADD)] | (reg << 21) | (reg << 16);
    }
#if !defined(_SOFT_FLOAT) && !defined(__NO_FPRS__)
    if (op >= V_FADD && op <= V_FDIV) {
        constexpr unsigned kFloat[] = {0xec00202a, 0xec002028, 0xec000132, 0xec002024};
        return kFloat[unsigned(op) - unsigned(V_FADD)] | (lane << 21) | (lane << 16);
    }
#endif
#else
    /*
     * The window's outgoing registers and f0..f4 are volatile. SPARC32
     * uses the V8 multiply instruction and stores only its low result.
     */
    constexpr unsigned kOps[] = {
        0x8000000c, 0x8020000c, 0x8050000c, 0x8008000c, 0x8010000c, 0x8018000c};
    if (op >= V_ADD && op <= V_XOR) {
        return kOps[unsigned(op) - unsigned(V_ADD)] | (reg << 25) | (reg << 14);
    }
#if !defined(__SOFTFP__) && !defined(_SOFT_FLOAT)
    if (op >= V_FADD && op <= V_FDIV) {
        return 0x81a00824u | ((unsigned(op) - unsigned(V_FADD)) << 7) | (lane << 25) | (lane << 14);
    }
#endif
#endif
    return 0;
}

/**
 * @brief Stores a zero- or sign-extended word in a 64-bit logical register.
 * @param out Borrowed native code stream.
 * @param reg Volatile register containing the low 32 bits.
 * @param home Physical location of the destination in bytes.
 * @param sign Whether to replicate bit 31 in the upper word.
 */
inline void Widen(Buffer& out, unsigned reg, unsigned home, bool sign) noexcept {
    /*
     * The low word is committed first so that the same temporary can
     * supply the upper word. Use the architectural zero register when possible.
     */
    Access(out, reg, kStack, home + kLow, true);
#if defined(XOS_ASM_ARCH_RISCV_FUNCTION_H)
    if (sign) {
        out.Put(0x41f05013u | (reg << 15) | (reg << 7));
    }
#elif defined(XOS_ASM_ARCH_POWERPC32_FUNCTION_H) || defined(XOS_ASM_ARCH_POWERPC64_FUNCTION_H)
    if (sign) {
        out.Put(0x7c00fe70u | (reg << 21) | (reg << 16));
    } else {
        out.Put(0x38000000u);
    }
#else
    if (sign) {
        out.Put(0x8138201fu | (reg << 25) | (reg << 14));
    }
#endif
    Access(out, sign ? reg : 0, kStack, home + 4 - kLow, true);
}

/**
 * @brief Gathers four sign bits into the low nibble of a scalar result.
 * @param out Borrowed native code stream.
 * @param source Physical frame offset of the first lane.
 * @param dest Physical frame offset of the result.
 */
inline void SignMask(Buffer& out, unsigned source, unsigned dest) noexcept {
#if defined(XOS_ASM_ARCH_POWERPC32_FUNCTION_H) || defined(XOS_ASM_ARCH_POWERPC64_FUNCTION_H)
    /*
     * RLWIMI inserts a single rotated sign bit without a separate mask.
     */
    constexpr unsigned kInsert[] = {0x508317bc, 0x50831f7a, 0x50832738};
    Access(out, 3, kStack, source, false);
    out.Put(0x54630ffeu);
    for (unsigned i = 0; i < 3; ++i) {
        Access(out, 4, kStack, source + 4 * (i + 1), false);
        out.Put(kInsert[i]);
    }
#else
    /*
     * Build the mask from the most significant lane down. RV64 needs
     * SRLIW because LW sign-extends its result to XLEN.
     */
    for (unsigned i = 4; i-- > 0;) {
        Access(out, kFirst + (i != 3), kStack, source + 4 * i, false);
#if defined(XOS_ASM_ARCH_RISCV_FUNCTION_H)
        out.Put((i == 3 ? 0x01f55513u : 0x01f5d593u) | (kXlen == 8 ? 8 : 0));
        if (i != 3) {
            out.Put(0x00a50533u);
            out.Put(0x00b56533u);
        }
#else
        out.Put(i == 3 ? 0x9132201fu : 0x9332601fu);
        if (i != 3) {
            out.Put(0x90020008u);
            out.Put(0x90120009u);
        }
#endif
    }
#endif
    Widen(out, kFirst, dest, false);
}

/**
 * @brief Gathers four checked word indices without reading outside the input group.
 * @param out Borrowed native code stream.
 * @param source Physical byte offset of the lookup table.
 * @param indices Physical byte offset of the unsigned indices.
 * @param dest Physical byte offset of the output group.
 */
inline void Shuffle(Buffer& out, unsigned source, unsigned indices, unsigned dest) noexcept {
    /*
     * Check each full-width index before scaling. Invalid indices select
     * zero. The first four argument registers stage overlapping outputs.
     */
#if defined(XOS_ASM_ARCH_RISCV_FUNCTION_H)
    out.Put(0x00400793u);
#elif defined(XOS_ASM_ARCH_POWERPC32_FUNCTION_H) || defined(XOS_ASM_ARCH_POWERPC64_FUNCTION_H)
    out.Put(0x39010000u | source);
#else
    out.Put(0x9a03a000u | source);
#endif
    for (unsigned i = 0; i < 4; ++i) {
        Access(out, kFirst + 4, kStack, indices + 4 * i, false);
#if defined(XOS_ASM_ARCH_RISCV_FUNCTION_H)
        out.Put(0x13u | ((kFirst + i) << 7));
        out.Put(0x00f77863u);
        out.Put(0x00271713u);
        out.Put(0x00270733u);
        Access(out, kFirst + i, 14, source, false);
#elif defined(XOS_ASM_ARCH_POWERPC32_FUNCTION_H) || defined(XOS_ASM_ARCH_POWERPC64_FUNCTION_H)
        out.Put(0x28070004u);
        out.Put(0x38000000u | ((3 + i) << 21));
        out.Put(0x4080000cu);
        out.Put(0x54e7103au);
        out.Put(0x7c08382eu | ((3 + i) << 21));
#else
        /*
         * The branch delay slot clears the destination on both paths.
         */
        out.Put(0x80a32004u);
        out.Put(0x1a800004u);
        out.Put(0x90102000u | (i << 25));
        out.Put(0x992b2002u);
        out.Put(0xd003400cu | (i << 25));
#endif
    }
    for (unsigned i = 0; i < 4; ++i) {
        Access(out, kFirst + i, kStack, dest + 4 * i, true);
    }
}

/**
 * @brief Stages all output lanes before committing an overlapping destination.
 * @param out Borrowed instruction buffer, unchanged on unsupported inputs.
 * @param ins Validated source instruction.
 * @return True when the instruction was emitted without a helper.
 */
[[nodiscard]] inline bool Emit(Buffer& out, const Instruction& ins) noexcept {
    using enum Opcode;
    if ((ins.value_ & 65535) != VectorLayout(16, 4)) {
        return false;
    }

    /*
     * Interpret lane numbers in memory order. A broadcast always takes
     * the numeric low word, even on big-endian systems.
     */

    const auto     op = ins.opcode_;
    const unsigned a = kBase + 8 * ins.left_, b = kBase + 8 * ins.right_,
                   d = kBase + 8 * ins.destination_;
    if (op == V_SIGN) {
        SignMask(out, a, d);
        return true;
    }
    if (op == V_SHUFFLE) {
        Shuffle(out, a, b, d);
        return true;
    }
    if (op == V_EXTRACT || op == V_EXTRACT_SIGNED || op == V_EXTEND || op == V_EXTEND_SIGNED) {
        /*
         * Load all inputs before writing either half of the widened result.
         */
        const bool sign = op == V_EXTEND_SIGNED || op == V_EXTRACT_SIGNED;
        if (op == V_EXTEND || op == V_EXTEND_SIGNED) {
            Access(out, kFirst, kStack, a, false);
            Access(out, kFirst + 1, kStack, a + 4, false);
            Widen(out, kFirst, d, sign);
            Widen(out, kFirst + 1, d + 8, sign);
        } else {
            Access(out, kFirst, kStack, a + 4 * unsigned(ins.value_ >> 16), false);
            Widen(out, kFirst, d, sign);
        }
        return true;
    }
    if (op == V_LOAD || op == V_STORE) {
        Transfer(out, a, op == V_STORE ? b : d, op == V_STORE);
        return true;
    }
    if (op == V_SPLAT) {
        Access(out, kFirst, kStack, a + kLow, false);
        for (unsigned i = 0; i < 16; i += 4) {
            Access(out, kFirst, kStack, d + i, true);
        }
        return true;
    }

    /*
     * A lane insert substitutes one load and leaves the other three unchanged.
     */
    const bool binary = op != V_COPY && op != V_INSERT;
    if (binary && !Arithmetic(op, 0)) {
        return false;
    }

    /*
     * Only the low halves of integer temporaries are observable. The
     * fourth floating temporary is disjoint from all four staged results.
     */
    const bool     floating = op >= V_FADD;
    const unsigned first    = floating ? 0 : kFirst;
    for (unsigned i = 0; i < 4; ++i) {
        const unsigned source = op == V_INSERT && (ins.value_ >> 16) == i ? b + kLow : a + 4 * i;
        Access(out, first + i, kStack, source, false, floating);
        if (binary) {
            Access(out, first + 4, kStack, b + 4 * i, false, floating);
            out.Put(Arithmetic(op, i));
        }
    }
    for (unsigned i = 0; i < 4; ++i) {
        Access(out, first + i, kStack, d + 4 * i, true, floating);
    }
    return true;
}

}

#endif

#endif
