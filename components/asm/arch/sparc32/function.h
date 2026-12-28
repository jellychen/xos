/**
 * @file function.h
 * @brief Emits sparc32 native caller frames and control transfers.
 */

#ifndef XOS_ASM_ARCH_SPARC32_FUNCTION_H
#define XOS_ASM_ARCH_SPARC32_FUNCTION_H

#include "../buffer.h"

namespace XOS::ASM::Detail {

/**
 * @brief Bytes per ABI register, first argument, result, indirect target and word order.
 */
inline constexpr unsigned kWidth  = 4;
inline constexpr unsigned kFirst  = 8;
inline constexpr unsigned kResult = 24;
inline constexpr unsigned kTarget = 1;
inline constexpr bool     kBig    = true;

/**
 * @brief Transfers one register fragment relative to the logical frame.
 * @param out Native instruction stream.
 * @param reg Hardware register.
 * @param offset Byte offset in the frame.
 * @param save True for a store.
 */
inline void Slot(Buffer& out, unsigned reg, unsigned offset, bool save) noexcept {
    const unsigned base = kWidth == 8 ? 2223 : 96;
    const unsigned code = save ? (kWidth == 8 ? 0xc0700000u : 0xc0200000u)
                               : (kWidth == 8 ? 0xc0580000u : 0xc0000000u);
    out.Put(code | (reg << 25) | (14u << 14) | 0x2000u | (base + offset));
}

/**
 * @brief Materializes an immediate without a literal pool.
 * @param out Native instruction stream.
 * @param reg Hardware destination.
 * @param value Target register bits.
 */
inline void Literal(Buffer& out, unsigned reg, Word value) noexcept {
    /*
     * OR positive eleven-bit chunks into the result, preserving all pointer bits.
     */
    for (int shift = kWidth == 8 ? 55 : 22; shift >= 0; shift -= 11) {
        const bool first = shift == (kWidth == 8 ? 55 : 22);
        if (!first) {
            out.Put((kWidth == 8 ? 0x8128300bu : 0x8128200bu) | (reg << 25) | (reg << 14));
        }
        out.Put(
            0x80102000u | (reg << 25) | ((first ? 0u : reg) << 14) |
            (static_cast<unsigned>(value >> shift) & 2047));
    }
}

/**
 * @brief Saves the return state, spills arguments and initializes observable slots.
 * @param out Native instruction stream.
 */
inline void Enter(Buffer& out) noexcept {
    /*
     * SAVE rotates the incoming window. On V9 the ABI stack pointer has a 2047-byte bias.
     */
    out.Put(0x9de3bc00u);
    for (unsigned i = 0; i < 32; i += kWidth) {
        if (!out.Used(i / 8)) {
            continue;
        }
        if (i < 6 * kWidth) {
            Slot(out, 24 + i / kWidth, i, true);
        } else {
            out.Put(0xd007a000u | (68 + i));
            Slot(out, 8, i, true);
        }
    }
    for (unsigned i = 32; i < 768; i += kWidth) {
        if (out.Used(i / 8)) {
            Slot(out, 0, i, true);
        }
    }
}

/**
 * @brief Resolves conditional and unconditional branches relative to the current PC.
 * @param out Native instruction stream.
 * @param op Branch kind.
 * @param source Condition register byte offset.
 * @param target Label byte offset.
 */
inline void Branch(Buffer& out, Opcode op, unsigned source, std::size_t target) noexcept {
    if (op != Opcode::JUMP) {
        Slot(out, 8, source, false);
        if constexpr (kWidth == 4) {
            Slot(out, 9, source + 4, false);
        }
        out.Put(kWidth == 8 ? 0x80920000u : 0x80920009u);
        const auto skip = op == Opcode::JUMP_ZERO ? 0x12800004u : 0x02800004u;
        out.Put(kWidth == 8 ? (skip ^ 0x00e80000u) : skip);
        out.Put(0x01000000u);
    }
    const auto delta = static_cast<std::int64_t>(target) - static_cast<std::int64_t>(out.size_);
    if (out.data_ && (delta < -(1 << 23) || delta >= (1 << 23))) {
        out.valid_ = false;
    }
    out.Put(0x10800000u | (static_cast<unsigned>(delta / 4) & 0x3fffff));
    out.Put(0x01000000u);
}

/**
 * @brief Restores a tail argument in its ABI location.
 * @param out Native instruction stream.
 * @param offset Outgoing byte position.
 * @param source Frame byte offset.
 */
inline void TailArgument(Buffer& out, unsigned offset, unsigned source) noexcept {
    if (offset < 6 * kWidth) {
        Slot(out, 24 + offset / kWidth, source, false);
    } else {
        Slot(out, 8, source, false);
        out.Put(0xd027a000u | (68 + offset));
    }
}

/**
 * @brief Restores the incoming stack and returns or transfers to a tail target.
 * @param out Native instruction stream.
 * @param tail True for a tail transfer.
 */
inline void Finish(Buffer& out, bool tail) noexcept {
    out.Put(tail ? 0x81c06000u : 0x81c7e008u);
    out.Put(0x81e80000u);
}

/**
 * @brief Places the logical register base in the first argument register.
 * @param out Native instruction stream.
 */
inline void FrameAddress(Buffer& out) noexcept {
    out.Put(0x9003a000u | (kWidth == 8 ? 2223u : 96u));
}

/**
 * @brief Calls the resolved helper while preserving the return state.
 * @param out Native instruction stream.
 */
inline void CallHelper(Buffer& out) noexcept {
    out.Put(0x9fc06000u);
    out.Put(0x01000000u);
}

}

#include "../word-function.h"

#endif
