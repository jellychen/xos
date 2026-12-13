/**
 * @file encode.h
 * @brief Encodes riscv64 binary integer functions.
 */

#ifndef XOS_ASM_ARCH_RISCV64_ENCODE_H
#define XOS_ASM_ARCH_RISCV64_ENCODE_H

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
     * RV64 requires sign extension of 32-bit results, including unsigned values.
     * Logical operations preserve the sign extension of both incoming arguments.
     */
    constexpr std::uint32_t kAdd   = 0x00b5053b;
    constexpr std::uint32_t kOps[] = {kAdd, kAdd | 0x40000000, 0x00b57533, 0x00b56533, 0x00b54533};
    constexpr std::uint32_t kReturn[] = {0x00008067};
    return WriteInstructions(operations, output, kOps, kReturn);
}

}

#endif
