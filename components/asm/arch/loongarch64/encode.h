/**
 * @file encode.h
 * @brief Encodes loongarch64 binary integer functions.
 */

#ifndef XOS_ASM_ARCH_LOONGARCH64_ENCODE_H
#define XOS_ASM_ARCH_LOONGARCH64_ENCODE_H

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
     * Word arithmetic on a0 and a1 followed by JIRL zero,ra,0.
     */
    constexpr std::uint32_t kOps[] = {0x00101484, 0x00111484, 0x00149484, 0x00151484, 0x00159484};
    constexpr std::uint32_t kReturn[] = {0x4c000020};
    return WriteInstructions(operations, output, kOps, kReturn);
}

}

#endif
