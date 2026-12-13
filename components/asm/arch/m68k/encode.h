/**
 * @file encode.h
 * @brief Encodes m68k binary integer functions.
 */

#ifndef XOS_ASM_ARCH_M68K_ENCODE_H
#define XOS_ASM_ARCH_M68K_ENCODE_H

#include "../publish.h"

namespace XOS::ASM::Detail {

/**
 * @brief Encodes a leaf function into caller-provided scratch storage.
 * @param operations Validated nonempty operation sequence.
 * @param output At least four bytes per operation plus sixteen framing bytes.
 * @return Initialized bytes borrowed from output, or an empty span if unsupported.
 */
[[nodiscard]] inline std::span<const std::uint8_t> Encode(
    [[maybe_unused]] std::span<const Op> operations,
    [[maybe_unused]] std::uint8_t*       output) noexcept {
    /*
     * Load the two stack arguments into caller-saved d0 and d1 before RTS.
     */
    constexpr std::uint16_t kEntry[]  = {0x202f, 4, 0x222f, 8};
    constexpr std::uint16_t kOps[]    = {0xd081, 0x9081, 0xc081, 0x8081, 0xb380};
    constexpr std::uint16_t kReturn[] = {0x4e75};
    return WriteInstructions(operations, output, kOps, kReturn, kEntry);
}
}

#endif
