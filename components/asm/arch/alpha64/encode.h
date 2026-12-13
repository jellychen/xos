/**
 * @file encode.h
 * @brief Encodes alpha64 binary integer functions.
 */

#ifndef XOS_ASM_ARCH_ALPHA64_ENCODE_H
#define XOS_ASM_ARCH_ALPHA64_ENCODE_H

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
     * Copy a0 into v0 with BIS and use a1 as the invariant right operand.
     */
    constexpr std::uint32_t kEntry[] = {0x46100400};
    constexpr std::uint32_t kOps[]   = {0x40110000, 0x40110120, 0x44110000, 0x44110400, 0x44110800};
    constexpr std::uint32_t kReturn[] = {0x6bfa8001};
    return WriteInstructions(operations, output, kOps, kReturn, kEntry);
}
}

#endif
