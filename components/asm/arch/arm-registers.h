/**
 * @file arm-registers.h
 * @brief AAPCS32 integer pairs. Preserve r9 for platforms that reserve it.
 */

#ifndef XOS_ASM_ARCH_ARM_REGISTERS_H
#define XOS_ASM_ARCH_ARM_REGISTERS_H

#if defined(XOS_ASM_ARCH_ARM_FUNCTION_H) || defined(XOS_ASM_ARCH_THUMB_FUNCTION_H)

namespace XOS::ASM::Detail::IntegerLeaf {
using enum Opcode;

/**
 * @brief Whether words need two registers and how many complete groups the ABI permits.
 */
constexpr bool     kPaired = true;
constexpr unsigned kColors = 6;

/**
 * @brief Maps an allocation color to its low word register.
 * @param c Allocation color for the logical word.
 * @return Physical register carrying the low bits.
 */
constexpr unsigned Low(unsigned c) {
    return c == 5 ? 11 : 2 * c;
}

/**
 * @brief Maps an allocation color to its high word register.
 * @param c Allocation color for the logical word.
 * @return Physical register carrying the high bits on paired targets.
 */
constexpr unsigned High(unsigned c) {
    return c == 4 ? 10 : Low(c) + 1;
}

/**
 * @brief Prepares incoming arguments and any nonvolatile registers used by the leaf.
 * @param out Borrowed buffer receiving native instruction bytes.
 */
inline void EnterLeaf(Buffer& out) noexcept {
    /*
     * Save r4..8, r10..11 and lr. Load the two stack arguments once.
     */
    ArmWord(out, 0xe92d4df0, 0xe92d4df0);
    for (unsigned i = 0; i < 4; ++i) {
        Fragment(out, 4 + i, 32 + 4 * i);
    }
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
inline void
Binary(Buffer& out, unsigned op, unsigned d, unsigned a, unsigned b, bool high) noexcept {
    constexpr unsigned kArm[] = {
        0xe0900000, 0xe0500000, 0xe0000000, 0xe1800000, 0xe0200000, 0xe0a00000, 0xe0c00000};
    constexpr unsigned kThumbOps[] = {
        0xeb100000, 0xebb00000, 0xea000000, 0xea400000, 0xea800000, 0xeb400000, 0xeb600000};
    if (high && op < 2) {
        op += 5;
    }
    ArmWord(out, kArm[op] | (a << 16) | (d << 12) | b, kThumbOps[op] | (a << 16) | (d << 8) | b);
}

/**
 * @brief Places the result in the ABI return registers and restores the caller.
 * @param out Borrowed buffer receiving native instruction bytes.
 * @param c Allocation color for the logical word.
 */
inline void ReturnLeaf(Buffer& out, unsigned c) noexcept {
    if (c) {
        Binary(out, 3, 0, Low(c), Low(c), false);
        Binary(out, 3, 1, High(c), High(c), true);
    }
    ArmWord(out, 0xe8bd8df0, 0xe8bd8df0);
}

/**
 * @brief Emits a fixed-size branch or marks an unencodable displacement as invalid.
 * @param out Borrowed buffer receiving native instruction bytes.
 * @param op Validated operation code.
 * @param c Allocation color for the logical word.
 * @param target Byte offset of the target label from the function entry.
 */
inline void BranchLeaf(Buffer& out, Opcode op, unsigned c, std::size_t target) noexcept {
    if (op != JUMP) {
        ArmWord(
            out, 0xe190e000u | (Low(c) << 16) | High(c), 0xea500e00u | (Low(c) << 16) | High(c));
    }
    const int delta     = static_cast<int>(target) - static_cast<int>(out.size_) - (kThumb ? 4 : 8);
    const unsigned cond = op == JUMP_ZERO ? 0 : op == JUMP_NONZERO ? 1 : 14;
    if constexpr (kThumb) {
        if (op != JUMP && (delta < -256 || delta > 254)) {
            out.valid_ = false;
        }
        const auto half = static_cast<unsigned>(delta / 2);
        out.Put(static_cast<std::uint16_t>(
            op == JUMP ? 0xe000 | (half & 2047) : 0xd000 | (cond << 8) | (half & 255)));
    } else {
        out.Put((cond << 28) | 0x0a000000u | (static_cast<unsigned>(delta / 4) & 0xffffff));
    }
}

}

#endif

#endif
