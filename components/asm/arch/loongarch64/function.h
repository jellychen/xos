/**
 * @file function.h
 * @brief Emits loongarch64 native caller frames and control transfers.
 */

#ifndef XOS_ASM_ARCH_LOONGARCH64_FUNCTION_H
#define XOS_ASM_ARCH_LOONGARCH64_FUNCTION_H

#include "../buffer.h"

namespace XOS::ASM::Detail {

/**
 * @brief Bytes per ABI register, first argument, result, indirect target and word order.
 */
inline constexpr unsigned kWidth  = 8;
inline constexpr unsigned kFirst  = 4;
inline constexpr unsigned kResult = 4;
inline constexpr unsigned kTarget = 12;
inline constexpr bool     kBig    = false;

/**
 * @brief Transfers one register fragment relative to the logical frame.
 * @param out Native instruction stream.
 * @param reg Hardware register.
 * @param offset Byte offset in the frame.
 * @param save True for a store.
 */
inline void Slot(Buffer& out, unsigned reg, unsigned offset, bool save) noexcept {
    const auto op = save ? (kWidth == 8 ? 0x29c00000u : 0x29800000u)
                         : (kWidth == 8 ? 0x28c00000u : 0x28800000u);
    out.Put(op | (offset << 10) | (3u << 5) | reg);
}

/**
 * @brief Materializes an immediate without a literal pool.
 * @param out Native instruction stream.
 * @param reg Hardware destination.
 * @param value Target register bits.
 */
inline void Literal(Buffer& out, unsigned reg, Word value) noexcept {
    out.Put(0x14000000u | ((static_cast<unsigned>(value) >> 12) << 5) | reg);
    out.Put(0x03800000u | ((static_cast<unsigned>(value) & 4095) << 10) | (reg << 5) | reg);
    if constexpr (kWidth == 8) {
        out.Put(0x16000000u | ((static_cast<unsigned>(value >> 32) & 0xfffff) << 5) | reg);
        out.Put(0x03000000u | (static_cast<unsigned>(value >> 52) << 10) | (reg << 5) | reg);
    }
}

/**
 * @brief Saves the return state, spills arguments and initializes observable slots.
 * @param out Native instruction stream.
 */
inline void Enter(Buffer& out) noexcept {
    out.Put((kWidth == 8 ? 0x02c00063u : 0x02800063u) | (3312u << 10));
    Slot(out, 1, 768, true);
    for (unsigned i = 0; i < 32; i += kWidth) {
        if (!out.Used(i / 8)) {
            continue;
        }
        Slot(out, 4 + i / kWidth, i, true);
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
        Slot(out, 4, source, false);
        if constexpr (kWidth == 4) {
            Slot(out, 5, source + 4, false);
            out.Put(0x00151484u);
        }
        out.Put((op == Opcode::JUMP_ZERO ? 0x5c000000u : 0x58000000u) | (2u << 10) | (4u << 5));
    }
    const unsigned delta = static_cast<unsigned>(target - out.size_) >> 2;
    out.Put(0x50000000u | ((delta & 65535) << 10) | ((delta >> 16) & 1023));
}

/**
 * @brief Restores a tail argument in its ABI location.
 * @param out Native instruction stream.
 * @param offset Outgoing byte position.
 * @param source Frame byte offset.
 */
inline void TailArgument(Buffer& out, unsigned offset, unsigned source) noexcept {
    Slot(out, 4 + offset / kWidth, source, false);
}

/**
 * @brief Restores the incoming stack and returns or transfers to a tail target.
 * @param out Native instruction stream.
 * @param tail True for a tail transfer.
 */
inline void Finish(Buffer& out, bool tail) noexcept {
    Slot(out, 1, 768, false);
    out.Put((kWidth == 8 ? 0x02c00063u : 0x02800063u) | (784u << 10));
    out.Put(tail ? 0x4c000180u : 0x4c000020u);
}

/**
 * @brief Places the logical register base in the first argument register.
 * @param out Native instruction stream.
 */
inline void FrameAddress(Buffer& out) noexcept {
    out.Put(0x00150064u);
}

/**
 * @brief Calls the resolved helper while preserving the return state.
 * @param out Native instruction stream.
 */
inline void CallHelper(Buffer& out) noexcept {
    out.Put(0x4c000181u);
}

}

#include "../word-function.h"

#endif
