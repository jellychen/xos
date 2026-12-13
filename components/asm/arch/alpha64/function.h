/**
 * @file function.h
 * @brief Emits alpha64 native caller frames and control transfers.
 */

#ifndef XOS_ASM_ARCH_ALPHA64_FUNCTION_H
#define XOS_ASM_ARCH_ALPHA64_FUNCTION_H

#include "../buffer.h"

namespace XOS::ASM::Detail {

/**
 * @brief Bytes per ABI register, first argument, result, indirect target and word order.
 */
inline constexpr unsigned kWidth  = 8;
inline constexpr unsigned kFirst  = 16;
inline constexpr unsigned kResult = 0;
inline constexpr unsigned kTarget = 27;
inline constexpr bool     kBig    = false;

/**
 * @brief Transfers one register fragment relative to the logical frame.
 * @param out Native instruction stream.
 * @param reg Hardware register.
 * @param offset Byte offset in the frame.
 * @param save True for a store.
 */
inline void Slot(Buffer& out, unsigned reg, unsigned offset, bool save) noexcept {
    out.Put((save ? 0xb41e0000u : 0xa41e0000u) | (reg << 21) | offset);
}

/**
 * @brief Materializes an immediate without a literal pool.
 * @param out Native instruction stream.
 * @param reg Hardware destination.
 * @param value Target register bits.
 */
inline void Literal(Buffer& out, unsigned reg, Word value) noexcept {
    /*
     * Accumulate fourteen-bit chunks with LDA to avoid signed immediate overflow.
     */
    for (int shift = 56; shift >= 0; shift -= 14) {
        if (shift != 56) {
            out.Put(0x48001720u | (reg << 21) | (14u << 13) | reg);
        }
        out.Put(
            0x20000000u | (reg << 21) | ((shift == 56 ? 31u : reg) << 16) |
            static_cast<unsigned>((value >> shift) & 16383));
    }
}

/**
 * @brief Saves the return state, spills arguments and initializes observable slots.
 * @param out Native instruction stream.
 */
inline void Enter(Buffer& out) noexcept {
    out.Put(0x23defcf0u);
    Slot(out, 26, 768, true);
    for (unsigned i = 0; i < 32; i += 8) {
        Slot(out, 16 + i / 8, i, true);
    }
    for (unsigned i = 32; i < 768; i += 8) {
        if (out.Used(i / 8)) {
            Slot(out, 31, i, true);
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
        Slot(out, 0, source, false);
    }
    const auto delta = static_cast<std::int64_t>(target) - static_cast<std::int64_t>(out.size_) - 4;
    if (out.data_ && (delta < -(1 << 22) || delta >= (1 << 22))) {
        out.valid_ = false;
    }
    const unsigned code = op == Opcode::JUMP        ? 0xc3e00000u
                          : op == Opcode::JUMP_ZERO ? 0xe4000000u
                                                    : 0xf4000000u;
    out.Put(code | (static_cast<unsigned>(delta / 4) & 0x1fffff));
}

/**
 * @brief Restores a tail argument in its ABI location.
 * @param out Native instruction stream.
 * @param offset Outgoing byte position.
 * @param source Frame byte offset.
 */
inline void TailArgument(Buffer& out, unsigned offset, unsigned source) noexcept {
    Slot(out, 16 + offset / 8, source, false);
}

/**
 * @brief Restores the incoming stack and returns or transfers to a tail target.
 * @param out Native instruction stream.
 * @param tail True for a tail transfer.
 */
inline void Finish(Buffer& out, bool tail) noexcept {
    Slot(out, 26, 768, false);
    out.Put(0x23de0310u);
    out.Put(tail ? 0x6bfb0000u : 0x6bfa8001u);
}

/**
 * @brief Places the logical register base in the first argument register.
 * @param out Native instruction stream.
 */
inline void FrameAddress(Buffer& out) noexcept {
    out.Put(0x221e0000u);
}

/**
 * @brief Calls the resolved helper while preserving the return state.
 * @param out Native instruction stream.
 */
inline void CallHelper(Buffer& out) noexcept {
    out.Put(0x6b5b4000u);
}

}

#include "../word-function.h"

#endif
