/**
 * @file encode.h
 * @brief Encodes arm binary integer functions.
 */

#ifndef XOS_ASM_ARCH_ARM_ENCODE_H
#define XOS_ASM_ARCH_ARM_ENCODE_H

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
     * A32 uses r0 and r1 and interworking return.
     */
    constexpr std::uint32_t kOps[] = {0xe0800001, 0xe0400001, 0xe0000001, 0xe1800001, 0xe0200001};
    constexpr std::uint32_t kReturn[] = {0xe12fff1e};
    return WriteInstructions(operations, output, kOps, kReturn);
}
}

#endif
