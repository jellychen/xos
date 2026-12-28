/**
 * @file word-registers.h
 * @brief Volatile registers or SPARC window registers for small integer functions.
 */

#ifndef XOS_ASM_ARCH_WORD_REGISTERS_H
#define XOS_ASM_ARCH_WORD_REGISTERS_H

#if defined(XOS_ASM_ARCH_WORD_FUNCTION_H)

namespace XOS::ASM::Detail::IntegerLeaf {
using enum Opcode;

/**
 * @brief Whether words need two registers and how many complete groups the ABI permits.
 */
constexpr bool kPaired = kWidth == 4;
#if defined(XOS_ASM_ARCH_S390X_FUNCTION_H)
constexpr unsigned kColors = 6;
#elif defined(XOS_ASM_ARCH_POWERPC32_FUNCTION_H)
constexpr unsigned kColors = 5;
#elif defined(XOS_ASM_ARCH_MIPS32_FUNCTION_H)
constexpr unsigned kColors = 6;
#else
constexpr unsigned kColors = kPaired ? 7 : 8;
#endif

#if defined(XOS_ASM_ARCH_POWERPC64_FUNCTION_H)
/**
 * @details The volatile count register is free in call-free leaves. Reject every
 * alternate entry, exit or use of the induction variable in the body or return.
 * @param program Validated instruction sequence borrowed for this call.
 * @param targets Resolved branch destinations, null for straight-line programs.
 * @return True only for a counted loop with one supported latch.
 */
inline bool CanUseCTR(std::span<const Instruction> program, const std::size_t* targets) noexcept {
    if (program.size() < 5 || !targets) {
        return false;
    }
    const auto  end    = program.size() - 2;
    const auto& branch = program[end];
    const auto& sub    = program[end - 1];
    if (branch.opcode_ != JUMP_NONZERO || sub.opcode_ != SUB || sub.left_ != branch.left_ ||
        sub.destination_ != branch.left_ || sub.left_ == sub.right_ ||
        program.back().opcode_ != RETURN || program.back().left_ == branch.left_) {
        return false;
    }
    const auto header = targets[end];
    if (!header || header >= end - 1) {
        return false;
    }
    const auto& step = program[header - 1];
    if (step.opcode_ != CONSTANT || step.value_ != 1 || step.destination_ != sub.right_) {
        return false;
    }
    for (std::size_t i = 0; i < end - 1; ++i) {
        const auto& ins = program[i];
        if (IsBranch(ins.opcode_) || Stops(ins.opcode_)) {
            return false;
        }
        if (i > header &&
            ((Reads(ins) & Bit(sub.left_)) || (Writes(ins) & (Bit(sub.left_) | Bit(sub.right_))))) {
            return false;
        }
    }
    return true;
}
#endif

/**
 * @brief Maps an allocation color to the first register in ABI order.
 * @param c Allocation color for the logical word.
 * @return First register of the assigned group.
 */
constexpr unsigned First(unsigned c) {
#if defined(XOS_ASM_ARCH_SPARC32_FUNCTION_H) || defined(XOS_ASM_ARCH_SPARC64_FUNCTION_H)
    const unsigned n = kPaired ? 2 * c : c;
    return n < 6 ? 24 + n : 16 + n - 6;
#elif defined(XOS_ASM_ARCH_S390X_FUNCTION_H)
    return (2 + c) % 6;
#else
    return kFirst + (kPaired ? 2 * c : c);
#endif
}

/**
 * @brief Maps an allocation color to its low word register.
 * @param c Allocation color for the logical word.
 * @return Physical register carrying the low bits.
 */
constexpr unsigned Low(unsigned c) {
    return First(c) + (kPaired && kBig);
}

/**
 * @brief Maps an allocation color to its high word register.
 * @param c Allocation color for the logical word.
 * @return Physical register carrying the high bits on paired targets.
 */
constexpr unsigned High(unsigned c) {
    return First(c) + !kBig;
}

/**
 * @brief Prepares incoming arguments and any nonvolatile registers used by the leaf.
 * @param out Borrowed buffer receiving native instruction bytes.
 */
inline void EnterLeaf([[maybe_unused]] Buffer& out) noexcept {
#if defined(XOS_ASM_ARCH_MIPS32_FUNCTION_H)
    for (unsigned i = 0; i < 4; ++i) {
        out.Put(0x8fa00000u | ((8 + i) << 16) | (16 + 4 * i));
    }
#elif defined(XOS_ASM_ARCH_SPARC32_FUNCTION_H) || defined(XOS_ASM_ARCH_SPARC64_FUNCTION_H)
    out.Put(0x9de3bc00u);
    if constexpr (kPaired) {
        out.Put(0xe007a05cu);
        out.Put(0xe207a060u);
    }
#endif
}

/**
 * @brief Encodes one fragment of a modular integer operation.
 * @param out Borrowed buffer receiving native instruction bytes.
 * @param op Target operation index or instruction byte.
 * @param d Destination register.
 * @param a Left input register.
 * @param b Right input register.
 * @param high Whether this fragment consumes carry or borrow from the low half.
 */
inline void Binary(
    Buffer&               out,
    unsigned              op,
    unsigned              d,
    unsigned              a,
    unsigned              b,
    [[maybe_unused]] bool high) noexcept {
#if defined(XOS_ASM_ARCH_MIPS32_FUNCTION_H) || defined(XOS_ASM_ARCH_MIPS64_FUNCTION_H)
    constexpr unsigned kOps[] = {
        kPaired ? 0x21u : 0x2du, kPaired ? 0x23u : 0x2fu, 0x24, 0x25, 0x26};
    const unsigned inputs = (a << 21) | (b << 16);

    /*
     * Keep the carry in v1, using v0 for the low sum before overwriting either input.
     */
    if (kPaired && !high && op < 2) {
        if (op == 0) {
            out.Put(inputs | 0x1021u);
            out.Put(0x0040182bu | (b << 16));
            out.Put(0x00400025u | (d << 11));
            return;
        }
        out.Put(inputs | 0x182bu);
    }
    out.Put(inputs | (d << 11) | kOps[op]);
    if (high && op < 2) {
        out.Put((d << 21) | (3 << 16) | (d << 11) | kOps[op]);
    }
#elif defined(XOS_ASM_ARCH_POWERPC32_FUNCTION_H) || defined(XOS_ASM_ARCH_POWERPC64_FUNCTION_H)
    if (op < 2) {
        const auto code =
            op == 0 ? (kPaired ? 0x7c000014u : 0x7c000214u) : (kPaired ? 0x7c000010u : 0x7c000050u);
        out.Put(
            code | (d << 21) | ((op ? b : a) << 16) | ((op ? a : b) << 11) | (high ? 0x100u : 0));
    } else {
        constexpr unsigned kOps[] = {0x7c000038, 0x7c000378, 0x7c000278};
        out.Put(kOps[op - 2] | (a << 21) | (d << 16) | (b << 11));
    }
#elif defined(XOS_ASM_ARCH_SPARC32_FUNCTION_H) || defined(XOS_ASM_ARCH_SPARC64_FUNCTION_H)
    constexpr unsigned kOps[] = {0x80000000, 0x80200000, 0x80080000, 0x80100000, 0x80180000};
    const unsigned     carry  = kPaired && op < 2 ? (high ? 0x00400000u : 0x00800000u) : 0;
    out.Put(kOps[op] | carry | (d << 25) | (a << 14) | b);
#elif defined(XOS_ASM_ARCH_LOONGARCH64_FUNCTION_H)
    constexpr unsigned kOps[] = {0x00108000, 0x00118000, 0x00148000, 0x00150000, 0x00158000};
    out.Put(kOps[op] | (b << 10) | (a << 5) | d);
#elif defined(XOS_ASM_ARCH_S390X_FUNCTION_H)
    if (d == b && a != d) {
        if (op == 1) {
            out.valid_ = false;
            return;
        }
        b = a;
        a = d;
    }
    if (d != a) {
        out.Bytes({0xb9, 0x04, 0, static_cast<std::uint8_t>((d << 4) | a)});
    }
    constexpr std::uint8_t kOps[] = {0x08, 0x09, 0x80, 0x81, 0x82};
    out.Bytes({0xb9, kOps[op], 0, static_cast<std::uint8_t>((d << 4) | b)});
#endif
}

/**
 * @brief Places the result in the ABI return registers and restores the caller.
 * @param out Borrowed buffer receiving native instruction bytes.
 * @param c Allocation color for the logical word.
 */
inline void ReturnLeaf(Buffer& out, unsigned c) noexcept {
    if (First(c) != kResult) {
        Binary(out, 3, kResult, First(c), First(c), false);
        if constexpr (kPaired) {
            Binary(out, 3, kResult + 1, First(c) + 1, First(c) + 1, true);
        }
    }
#if defined(XOS_ASM_ARCH_MIPS32_FUNCTION_H) || defined(XOS_ASM_ARCH_MIPS64_FUNCTION_H)
    out.Put(0x03e00008u);
    out.Put(0u);
#elif defined(XOS_ASM_ARCH_POWERPC32_FUNCTION_H) || defined(XOS_ASM_ARCH_POWERPC64_FUNCTION_H)
    out.Put(0x4e800020u);
#elif defined(XOS_ASM_ARCH_SPARC32_FUNCTION_H) || defined(XOS_ASM_ARCH_SPARC64_FUNCTION_H)
    Finish(out, false);
#elif defined(XOS_ASM_ARCH_LOONGARCH64_FUNCTION_H)
    out.Put(0x4c000020u);
#elif defined(XOS_ASM_ARCH_S390X_FUNCTION_H)
    out.Bytes({0x07, 0xfe});
#endif
}

/**
 * @brief Emits a fixed-size branch or marks an unencodable displacement as invalid.
 * @param out Borrowed buffer receiving native instruction bytes.
 * @param op Validated operation code.
 * @param c Allocation color for the logical word.
 * @param target Byte offset of the target label from the function entry.
 */
inline void BranchLeaf(Buffer& out, Opcode op, unsigned c, std::size_t target) noexcept {
    unsigned reg = Low(c);
#if defined(XOS_ASM_ARCH_MIPS32_FUNCTION_H) || defined(XOS_ASM_ARCH_MIPS64_FUNCTION_H)
    if (kPaired && op != JUMP) {
        Binary(out, 3, 2, reg, High(c), false);
        reg = 2;
    }
    const auto delta = static_cast<unsigned>(target - out.size_ - 4);
    out.Put(
        (op == JUMP_NONZERO ? 0x14000000u : 0x10000000u) | (op == JUMP ? 0 : reg << 21) |
        ((delta >> 2) & 65535));
    out.Put(0u);
#elif defined(XOS_ASM_ARCH_POWERPC32_FUNCTION_H) || defined(XOS_ASM_ARCH_POWERPC64_FUNCTION_H)
    if (op != JUMP) {
        if constexpr (kPaired) {
            Binary(out, 3, 0, reg, High(c), false);
            reg = 0;
        }
        out.Put((kPaired ? 0x2c000000u : 0x2c200000u) | (reg << 16));
    }
    const auto delta = static_cast<unsigned>(target - out.size_);
    if (op == JUMP) {
        out.Put(0x48000000u | (delta & 0x03fffffc));
    } else {
        out.Put((op == JUMP_ZERO ? 0x41820000u : 0x40820000u) | (delta & 0xfffc));
    }
#elif defined(XOS_ASM_ARCH_SPARC32_FUNCTION_H) || defined(XOS_ASM_ARCH_SPARC64_FUNCTION_H)
    if (op != JUMP) {
        out.Put(0x80900000u | (reg << 14) | (kPaired ? High(c) : 0));
    }
    const auto delta = static_cast<unsigned>(target - out.size_) >> 2;
    if (op == JUMP) {
        out.Put(0x10800000u | (delta & 0x3fffff));
    } else {
        out.Put(
            (op == JUMP_ZERO ? 0x02800000u : 0x12800000u) ^ (kPaired ? 0u : 0xe80000u) ^
            (delta & (kPaired ? 0x3fffffu : 0x7ffffu)));
    }
    out.Put(0x01000000u);
#elif defined(XOS_ASM_ARCH_LOONGARCH64_FUNCTION_H)
    const auto delta = static_cast<unsigned>(target - out.size_) >> 2;
    out.Put(
        (op == JUMP_NONZERO ? 0x5c000000u : 0x58000000u) | ((delta & 65535) << 10) |
        (op == JUMP ? 0 : reg << 5));
#elif defined(XOS_ASM_ARCH_S390X_FUNCTION_H)
    if (op != JUMP) {
        out.Bytes({0xb9, 0x02, 0, static_cast<std::uint8_t>(reg * 17)});
    }
    const auto delta = static_cast<unsigned>(target - out.size_) >> 1;
    out.Bytes(
        {0xa7,
         static_cast<std::uint8_t>(
             op == JUMP        ? 0xf4
             : op == JUMP_ZERO ? 0x84
                               : 0x74),
         static_cast<std::uint8_t>(delta >> 8),
         static_cast<std::uint8_t>(delta)});
#endif
}

}

#endif

#endif
