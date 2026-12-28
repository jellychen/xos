/**
 * @file function.h
 * @brief Emits s390x native caller frames and control transfers.
 */

#ifndef XOS_ASM_ARCH_S390X_FUNCTION_H
#define XOS_ASM_ARCH_S390X_FUNCTION_H

#include "../buffer.h"

namespace XOS::ASM::Detail {

/**
 * @brief Bytes per ABI register, first argument, result, indirect target and word order.
 */
inline constexpr unsigned kWidth  = 8;
inline constexpr unsigned kFirst  = 2;
inline constexpr unsigned kResult = 2;
inline constexpr unsigned kTarget = 1;
inline constexpr bool     kBig    = true;

/**
 * @brief Writes a big-endian RIL immediate in instruction byte order.
 * @param out Native stream.
 * @param value Immediate bits.
 */
inline void Immediate(Buffer& out, unsigned value) noexcept {
    for (int shift = 24; shift >= 0; shift -= 8) {
        out.Put(static_cast<std::uint8_t>(value >> shift));
    }
}

/**
 * @brief Transfers one register fragment relative to the logical frame.
 * @param out Native instruction stream.
 * @param reg Hardware register.
 * @param offset Byte offset in the frame.
 * @param save True for a store.
 */
inline void Slot(Buffer& out, unsigned reg, unsigned offset, bool save) noexcept {
    const auto displacement = offset + 160;
    out.Bytes(
        {0xe3,
         static_cast<std::uint8_t>(reg << 4),
         static_cast<std::uint8_t>(0xf0 | (displacement >> 8)),
         static_cast<std::uint8_t>(displacement),
         0,
         static_cast<std::uint8_t>(save ? 0x24 : 0x04)});
}

/**
 * @brief Materializes an immediate without a literal pool.
 * @param out Native instruction stream.
 * @param reg Hardware destination.
 * @param value Target register bits.
 */
inline void Literal(Buffer& out, unsigned reg, Word value) noexcept {
    out.Bytes({0xc0, static_cast<std::uint8_t>((reg << 4) | 15)});
    Immediate(out, static_cast<unsigned>(value));
    out.Bytes({0xc0, static_cast<std::uint8_t>((reg << 4) | 8)});
    Immediate(out, static_cast<unsigned>(value >> 32));
}

/**
 * @brief Saves the return state, spills arguments and initializes observable slots.
 * @param out Native instruction stream.
 */
inline void Enter(Buffer& out) noexcept {
    out.Bytes({0xa7, 0xfb, 0xfc, 0x50});
    Slot(out, 14, 768, true);
    for (unsigned i = 0; i < 32; i += 8) {
        if (!out.Used(i / 8)) {
            continue;
        }
        Slot(out, 2 + i / 8, i, true);
    }
    if (!out.NeedsZero()) {
        return;
    }
    out.Bytes({0xa7, 0x09, 0, 0});
    for (unsigned i = 32; i < 768; i += 8) {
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
        Slot(out, 0, source, false);
        out.Bytes({0xb9, 0x02, 0, 0});
    }
    const auto displacement = static_cast<unsigned>((target - out.size_) / 2);
    out.Bytes(
        {0xc0,
         static_cast<std::uint8_t>(
             op == Opcode::JUMP        ? 0xf4
             : op == Opcode::JUMP_ZERO ? 0x84
                                       : 0x74)});
    Immediate(out, displacement);
}

/**
 * @brief Restores a tail argument in its ABI location.
 * @param out Native instruction stream.
 * @param offset Outgoing byte position.
 * @param source Frame byte offset.
 */
inline void TailArgument(Buffer& out, unsigned offset, unsigned source) noexcept {
    Slot(out, 2 + offset / 8, source, false);
}

/**
 * @brief Restores the incoming stack and returns or transfers to a tail target.
 * @param out Native instruction stream.
 * @param tail True for a tail transfer.
 */
inline void Finish(Buffer& out, bool tail) noexcept {
    Slot(out, 14, 768, false);
    out.Bytes({0xa7, 0xfb, 0x03, 0xb0, 0x07, static_cast<std::uint8_t>(tail ? 0xf1 : 0xfe)});
}

/**
 * @brief Places the logical register base in the first argument register.
 * @param out Native instruction stream.
 */
inline void FrameAddress(Buffer& out) noexcept {
    out.Bytes({0x41, 0x20, 0xf0, 0xa0});
}

/**
 * @brief Calls the resolved helper while preserving the return state.
 * @param out Native instruction stream.
 */
inline void CallHelper(Buffer& out) noexcept {
    out.Bytes({0x0d, 0xe1});
}

}

#include "../word-function.h"

#endif
