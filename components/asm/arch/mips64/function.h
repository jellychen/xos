/**
 * @file function.h
 * @brief Emits mips64 native caller frames and control transfers.
 */

#ifndef XOS_ASM_ARCH_MIPS64_FUNCTION_H
#define XOS_ASM_ARCH_MIPS64_FUNCTION_H

#include "../buffer.h"

namespace XOS::ASM::Detail {

/**
 * @brief Bytes per ABI register, first argument, result, indirect target and word order.
 */
inline constexpr unsigned kWidth  = 8;
inline constexpr unsigned kFirst  = 4;
inline constexpr unsigned kResult = 2;
inline constexpr unsigned kTarget = 25;
inline constexpr bool     kBig    = std::endian::native == std::endian::big;

/**
 * @brief Transfers one register fragment relative to the logical frame.
 * @param out Native instruction stream.
 * @param reg Hardware register.
 * @param offset Byte offset in the frame.
 * @param save True for a store.
 */
inline void Slot(Buffer& out, unsigned reg, unsigned offset, bool save) noexcept {
    out.Put(
        (save ? (kWidth == 8 ? 0xffa00000u : 0xafa00000u)
              : (kWidth == 8 ? 0xdfa00000u : 0x8fa00000u)) |
        (reg << 16) | (offset + 32));
}

/**
 * @brief Materializes an immediate without a literal pool.
 * @param out Native instruction stream.
 * @param reg Hardware destination.
 * @param value Target register bits.
 */
inline void Literal(Buffer& out, unsigned reg, Word value) noexcept {
    /*
     * ORI supplies unsigned chunks. Shift through all pieces in most significant order.
     */
    for (int shift = kWidth * 8 - 16; shift >= 0; shift -= 16) {
        const bool first = shift == static_cast<int>(kWidth * 8 - 16);
        if (!first) {
            out.Put((reg << 16) | (reg << 11) | (16u << 6) | (kWidth == 8 ? 0x38u : 0u));
        }
        out.Put(
            0x34000000u | ((first ? 0 : reg) << 21) | (reg << 16) |
            static_cast<unsigned>((value >> shift) & 65535));
    }
}

/**
 * @brief Saves the return state, spills arguments and initializes observable slots.
 * @param out Native instruction stream.
 */
inline void Enter(Buffer& out) noexcept {
    /*
     * Reserve 32 bytes of outgoing argument space and a separate saved ra slot.
     */
    out.Put(kWidth == 8 ? 0x67bdfcd0u : 0x27bdfcd0u);
    Slot(out, 31, 768, true);
    for (unsigned i = 0; i < 32; i += kWidth) {
        if (!out.Used(i / 8)) {
            continue;
        }
        if (i < 4 * kWidth) {
            Slot(out, 4 + i / kWidth, i, true);
        } else {
            Slot(out, 2, 816 + i - 32, false);
            Slot(out, 2, i, true);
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
    /*
     * The displacement excludes the branch itself. Keep the delay slot side-effect free.
     */
    if (op != Opcode::JUMP) {
        Slot(out, 2, source, false);
        if constexpr (kWidth == 4) {
            Slot(out, 3, source + 4, false);
            out.Put(0x00431025u);
        }
    }
    const auto delta = static_cast<std::int64_t>(target) - static_cast<std::int64_t>(out.size_) - 4;
    if (out.data_ && (delta < -131072 || delta >= 131072)) {
        out.valid_ = false;
    }
    const unsigned code = op == Opcode::JUMP        ? 0x10000000
                          : op == Opcode::JUMP_ZERO ? 0x10400000
                                                    : 0x14400000;
    out.Put(code | (static_cast<unsigned>(delta / 4) & 65535));
    out.Put(0u);
}

/**
 * @brief Restores a tail argument in its ABI location.
 * @param out Native instruction stream.
 * @param offset Outgoing byte position.
 * @param source Frame byte offset.
 */
inline void TailArgument(Buffer& out, unsigned offset, unsigned source) noexcept {
    if (offset < 4 * kWidth) {
        Slot(out, 4 + offset / kWidth, source, false);
    } else {
        Slot(out, 2, source, false);
        Slot(out, 2, 816 + offset - 32, true);
    }
}

/**
 * @brief Restores the incoming stack and returns or transfers to a tail target.
 * @param out Native instruction stream.
 * @param tail True for a tail transfer.
 */
inline void Finish(Buffer& out, bool tail) noexcept {
    Slot(out, 31, 768, false);
    out.Put(kWidth == 8 ? 0x67bd0330u : 0x27bd0330u);
    out.Put(tail ? 0x03200009u : 0x03e00009u);
    out.Put(0u);
}

/**
 * @brief Places the logical register base in the first argument register.
 * @param out Native instruction stream.
 */
inline void FrameAddress(Buffer& out) noexcept {
    out.Put(kWidth == 8 ? 0x67a40020u : 0x27a40020u);
}

/**
 * @brief Calls the resolved helper while preserving the return state.
 * @param out Native instruction stream.
 */
inline void CallHelper(Buffer& out) noexcept {
    out.Put(0x0320f809u);
    out.Put(0u);
}

}

#include "../word-function.h"

#endif
