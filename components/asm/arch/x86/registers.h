/**
 * @file registers.h
 * @brief Keep one word in the low lane of each volatile SSE2 register on i386.
 */

#ifndef XOS_ASM_ARCH_X86_REGISTERS_H
#define XOS_ASM_ARCH_X86_REGISTERS_H

#include "../buffer.h"

namespace XOS::ASM::Detail::IntegerLeaf {
using enum Opcode;

/**
 * @brief Whether words need two registers and how many complete groups the ABI permits.
 */
constexpr bool     kPaired = false;
constexpr unsigned kColors = 7;

/**
 * @brief Maps an allocation color to its low word register.
 * @param c Allocation color for the logical word.
 * @return Physical register carrying the low bits.
 */
constexpr unsigned Low(unsigned c) {
    return c;
}

/**
 * @brief Maps an allocation color to its high word register.
 * @param c Allocation color for the logical word.
 * @return Physical register carrying the high bits on paired targets.
 */
constexpr unsigned High(unsigned c) {
    return c;
}

/**
 * @brief Prepares incoming arguments and any nonvolatile registers used by the leaf.
 * @param out Borrowed buffer receiving native instruction bytes.
 */
inline void EnterLeaf(Buffer& out) noexcept {
    out.Bytes({0xf3, 0x0f, 0x1e, 0xfb});
    for (unsigned c = 0; c < 4; ++c) {
        out.Bytes(
            {0xf3,
             0x0f,
             0x7e,
             static_cast<std::uint8_t>(0x44 | (c << 3)),
             0x24,
             static_cast<std::uint8_t>(4 + c * 8)});
    }
}

/**
 * @brief Emits an SSE2 register instruction with the mandatory operand-size prefix.
 * @param out Borrowed buffer receiving native instruction bytes.
 * @param op Target operation index or instruction byte.
 * @param d Destination register.
 * @param a Left input register.
 */
inline void Xmm(Buffer& out, std::uint8_t op, unsigned d, unsigned a) noexcept {
    out.Bytes({0x66, 0x0f, op, static_cast<std::uint8_t>(0xc0 | (d << 3) | a)});
}

/**
 * @brief Constructs the low 64-bit lane from an immediate.
 * @param out Borrowed buffer receiving native instruction bytes.
 * @param d Destination register.
 * @param val 64-bit immediate bit pattern.
 */
inline void Literal(Buffer& out, unsigned d, Word val) noexcept {
    out.Bytes({0xb8});
    out.Put(static_cast<unsigned>(val));
    Xmm(out, 0x6e, d, 0);
    if (val >> 32) {
        out.Bytes({0xb8});
        out.Put(static_cast<unsigned>(val >> 32));
        Xmm(out, 0x6e, 7, 0);
        Xmm(out, 0x62, d, 7);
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
inline void Binary(
    Buffer&               out,
    unsigned              op,
    unsigned              d,
    unsigned              a,
    unsigned              b,
    [[maybe_unused]] bool high) noexcept {
    constexpr std::uint8_t kOps[] = {0xd4, 0xfb, 0xdb, 0xeb, 0xef};
    if (d == b && a != b) {
        if (op == 1) {
            Xmm(out, 0x6f, 7, a);
            Xmm(out, kOps[op], 7, b);
            Xmm(out, 0x6f, d, 7);
            return;
        }
        b = a;
    } else if (d != a) {
        Xmm(out, 0x6f, d, a);
    }
    Xmm(out, kOps[op], d, b);
}

/**
 * @brief Places the result in the ABI return registers and restores the caller.
 * @param out Borrowed buffer receiving native instruction bytes.
 * @param c Allocation color for the logical word.
 */
inline void ReturnLeaf(Buffer& out, unsigned c) noexcept {
    Xmm(out, 0x7e, c, 0);
    Xmm(out, 0x73, 2, c);
    out.Bytes({32});
    Xmm(out, 0x7e, c, 2);
    out.Bytes({0xc3});
}

/**
 * @brief Emits a fixed-size branch or marks an unencodable displacement as invalid.
 * @param out Borrowed buffer receiving native instruction bytes.
 * @param op Validated operation code.
 * @param c Allocation color for the logical word.
 * @param target Byte offset of the target label from the function entry.
 */
inline void BranchLeaf(Buffer& out, Opcode op, unsigned c, std::size_t target) noexcept {
    if (op == JUMP) {
        out.Bytes({0xe9});
    } else {
        /*
         * MOVQ and MOVD zero the unused upper lane. Compare all bytes against zero.
         */
        Xmm(out, 0xef, 7, 7);
        Xmm(out, 0x76, 7, c);
        Xmm(out, 0xd7, 0, 7);
        out.Bytes(
            {0x3d,
             0xff,
             0xff,
             0,
             0,
             0x0f,
             static_cast<std::uint8_t>(op == JUMP_ZERO ? 0x84 : 0x85)});
    }
    out.Put(static_cast<unsigned>(target - out.size_ - 4));
}

}

#endif
