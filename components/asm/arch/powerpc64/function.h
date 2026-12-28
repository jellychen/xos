/**
 * @file function.h
 * @brief Emits powerpc64 native caller frames and control transfers.
 */

#ifndef XOS_ASM_ARCH_POWERPC64_FUNCTION_H
#define XOS_ASM_ARCH_POWERPC64_FUNCTION_H

#include "../buffer.h"

namespace XOS::ASM::Detail {

/**
 * @brief Bytes per ABI register, first argument, result, indirect target and word order.
 */
inline constexpr unsigned kWidth  = 8;
inline constexpr unsigned kFirst  = 3;
inline constexpr unsigned kResult = 3;
inline constexpr unsigned kTarget = 12;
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
        (save ? (kWidth == 8 ? 0xf8010000u : 0x90010000u)
              : (kWidth == 8 ? 0xe8010000u : 0x80010000u)) |
        (reg << 21) | (offset + 112));
}

/**
 * @brief Materializes an immediate without a literal pool.
 * @param out Native instruction stream.
 * @param reg Hardware destination.
 * @param value Target register bits.
 */
inline void Literal(Buffer& out, unsigned reg, Word value) noexcept {
    const auto     high   = static_cast<unsigned>(value >> 32);
    const auto     low    = static_cast<unsigned>(value);
    const unsigned fields = (reg << 21) | (reg << 16);
    if constexpr (kWidth == 8) {
        /*
         * Construct the upper half, shift it into position and insert both low halves.
         */
        out.Put(0x3c000000u | (reg << 21) | (high >> 16));
        out.Put(0x60000000u | fields | (high & 65535));
        out.Put(0x780007c6u | fields);
        out.Put(0x64000000u | fields | (low >> 16));
    } else {
        out.Put(0x3c000000u | (reg << 21) | (low >> 16));
    }
    out.Put(0x60000000u | fields | (low & 65535));
}

/**
 * @brief Saves the return state, spills arguments and initializes observable slots.
 * @param out Native instruction stream.
 */
inline void Enter(Buffer& out) noexcept {
    out.Put(0x7c0802a6u);
    out.Put(kWidth == 8 ? 0xf821fc81u : 0x9421fc80u);
    Slot(out, 0, 768, true);
    if constexpr (kWidth == 8) {
        Slot(out, 2, 776, true);
    }
    for (unsigned i = 0; i < 32; i += kWidth) {
        if (!out.Used(i / 8)) {
            continue;
        }
        Slot(out, 3 + i / kWidth, i, true);
    }
    if (!out.NeedsZero()) {
        return;
    }
    out.Put(0x38000000u);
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
        Slot(out, 3, source, false);
        if constexpr (kWidth == 4) {
            Slot(out, 4, source + 4, false);
            out.Put(0x7c632378u);
        }
        out.Put(kWidth == 8 ? 0x2c230000u : 0x2c030000u);
        out.Put(op == Opcode::JUMP_ZERO ? 0x40820008u : 0x41820008u);
    }
    const auto delta = static_cast<std::int64_t>(target) - static_cast<std::int64_t>(out.size_);
    if (out.data_ && (delta < -(1 << 25) || delta >= (1 << 25))) {
        out.valid_ = false;
    }
    out.Put(0x48000000u | (static_cast<unsigned>(delta) & 0x03fffffc));
}

/**
 * @brief Restores a tail argument in its ABI location.
 * @param out Native instruction stream.
 * @param offset Outgoing byte position.
 * @param source Frame byte offset.
 */
inline void TailArgument(Buffer& out, unsigned offset, unsigned source) noexcept {
    Slot(out, 3 + offset / kWidth, source, false);
}

/**
 * @brief Restores the incoming stack and returns or transfers to a tail target.
 * @param out Native instruction stream.
 * @param tail True for a tail transfer.
 */
inline void Finish(Buffer& out, bool tail) noexcept {
    Slot(out, 0, 768, false);
    if constexpr (kWidth == 8) {
        Slot(out, 2, 776, false);
    }
    out.Put(0x7c0803a6u);
    out.Put(0x38210380u);
    if (tail) {
        out.Put(0x7d8903a6u);
    }
    out.Put(tail ? 0x4e800420u : 0x4e800020u);
}

/**
 * @brief Places the logical register base in the first argument register.
 * @param out Native instruction stream.
 */
inline void FrameAddress(Buffer& out) noexcept {
    out.Put(0x38610070u);
}

/**
 * @brief Calls the resolved helper while preserving the return state.
 * @param out Native instruction stream.
 */
inline void CallHelper(Buffer& out) noexcept {
    out.Put(0x7d8903a6u);
    out.Put(0x4e800421u);
    if constexpr (kWidth == 8) {
        Slot(out, 2, 776, false);
    }
}

}

#include "../word-function.h"

#endif
