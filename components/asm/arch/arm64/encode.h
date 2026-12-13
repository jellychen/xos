/**
 * @file encode.h
 * @brief Encodes arm64 binary integer functions.
 */

#ifndef XOS_ASM_ARCH_ARM64_ENCODE_H
#define XOS_ASM_ARCH_ARM64_ENCODE_H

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
     * BTI c, operation w0,w0,w1, RET.
     */
    constexpr std::uint32_t kOps[]   = {0x0b010000, 0x4b010000, 0x0a010000, 0x2a010000, 0x4a010000};
    constexpr std::uint32_t kEntry[] = {0xd503245f};
    constexpr std::uint32_t kReturn[] = {0xd65f03c0};
    return WriteInstructions(operations, output, kOps, kReturn, kEntry);
}

}

#endif
