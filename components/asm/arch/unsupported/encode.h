/**
 * @file encode.h
 * @brief Encodes unsupported binary integer functions.
 */

#ifndef XOS_ASM_ARCH_UNSUPPORTED_ENCODE_H
#define XOS_ASM_ARCH_UNSUPPORTED_ENCODE_H

#include "../publish.h"

#define XOS_ASM_NO_ENCODER 1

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
    return {};
}
}

#endif
