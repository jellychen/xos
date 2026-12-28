/**
 * @file riscv-registers.h
 * @brief RV32 and RV64 argument registers and temporaries. Reserve t0 and t1 for the sum and carry.
 */

#ifndef XOS_ASM_ARCH_RISCV_REGISTERS_H
#define XOS_ASM_ARCH_RISCV_REGISTERS_H

#if defined(XOS_ASM_ARCH_RISCV32_FUNCTION_H) || defined(XOS_ASM_ARCH_RISCV64_FUNCTION_H)

namespace XOS::ASM::Detail::IntegerLeaf {
using enum Opcode;

/**
 * @brief Whether words need two registers and how many complete groups the ABI permits.
 */
constexpr bool     kPaired = kXlen == 4;
constexpr unsigned kColors = kPaired ? 6 : 8;

/**
 * @brief Maps an allocation color to its low word register.
 * @param c Allocation color for the logical word.
 * @return Physical register carrying the low bits.
 */
constexpr unsigned Low(unsigned c) {
    return kPaired ? (c < 4 ? 10 + 2 * c : 28 + 2 * (c - 4)) : 10 + c;
}

/**
 * @brief Maps an allocation color to its high word register.
 * @param c Allocation color for the logical word.
 * @return Physical register carrying the high bits on paired targets.
 */
constexpr unsigned High(unsigned c) {
    return Low(c) + 1;
}

/**
 * @brief Prepares incoming arguments and any nonvolatile registers used by the leaf.
 * @param out Borrowed buffer receiving native instruction bytes.
 */
inline void EnterLeaf([[maybe_unused]] Buffer& out) noexcept {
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
    constexpr unsigned kOps[] = {0x33, 0x40000033, 0x7033, 0x6033, 0x4033};

    /*
     * SLTU must see both old operands, including when d aliases b.
     */
    if (kPaired && !high && op < 2) {
        if (op == 0) {
            out.Put(0x2b3u | (a << 15) | (b << 20));
            out.Put(0x3033u | (6 << 7) | (5 << 15) | (b << 20));
            out.Put(0x28013u | (d << 7));
            return;
        }
        out.Put(0x3333u | (a << 15) | (b << 20));
    }
    out.Put(kOps[op] | (d << 7) | (a << 15) | (b << 20));
    if (high && op < 2) {
        out.Put(kOps[op] | (d << 7) | (d << 15) | (6 << 20));
    }
}

/**
 * @brief Places the result in the ABI return registers and restores the caller.
 * @param out Borrowed buffer receiving native instruction bytes.
 * @param c Allocation color for the logical word.
 */
inline void ReturnLeaf(Buffer& out, unsigned c) noexcept {
    if (c) {
        out.Put(0x513u | (Low(c) << 15));
        if constexpr (kPaired) {
            out.Put(0x593u | (High(c) << 15));
        }
    }
    out.Put(0x8067u);
}

/**
 * @brief Emits a fixed-size branch or marks an unencodable displacement as invalid.
 * @param out Borrowed buffer receiving native instruction bytes.
 * @param op Validated operation code.
 * @param c Allocation color for the logical word.
 * @param target Byte offset of the target label from the function entry.
 */
inline void BranchLeaf(Buffer& out, Opcode op, unsigned c, std::size_t target) noexcept {
    unsigned reg = op == JUMP ? 0 : Low(c);
    if (kPaired && op != JUMP) {
        Binary(out, 3, 5, reg, High(c), false);
        reg = 5;
    }
    const unsigned delta = static_cast<unsigned>(target - out.size_);
    out.Put(
        (op == JUMP_NONZERO ? 0x1063u : 0x63u) | (reg << 15) | ((delta & 0x1000) << 19) |
        ((delta & 0x7e0) << 20) | ((delta & 0x1e) << 7) | ((delta & 0x800) >> 4));
}

}

#endif

#endif
