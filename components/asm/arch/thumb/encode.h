/**
 * @file encode.h
 * @brief Encodes thumb binary integer functions.
 */

#ifndef XOS_ASM_ARCH_THUMB_ENCODE_H
#define XOS_ASM_ARCH_THUMB_ENCODE_H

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
     * Thumb updates r0 from r0 and r1 and returns through BX LR.
     */
    constexpr std::uint16_t kOps[]    = {0x1840, 0x1a40, 0x4008, 0x4308, 0x4048};
    constexpr std::uint16_t kReturn[] = {0x4770};
    return WriteInstructions(operations, output, kOps, kReturn);
}

}

#endif
