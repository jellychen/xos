/**
 * @file encode.h
 * @brief Encodes mips32 binary integer functions.
 */

#ifndef XOS_ASM_ARCH_MIPS32_ENCODE_H
#define XOS_ASM_ARCH_MIPS32_ENCODE_H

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
     * Use non-trapping arithmetic on a0 and a1. Reserve the return delay slot.
     */
    constexpr std::uint32_t kOps[]   = {0x00451021, 0x00451023, 0x00451024, 0x00451025, 0x00451026};
    constexpr std::uint32_t kEntry[] = {0x00801025};
    constexpr std::uint32_t kReturn[] = {0x03e00009, 0};
    return WriteInstructions(operations, output, kOps, kReturn, kEntry);
}

}

#endif
