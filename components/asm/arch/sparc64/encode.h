/**
 * @file encode.h
 * @brief Encodes sparc64 binary integer functions.
 */

#ifndef XOS_ASM_ARCH_SPARC64_ENCODE_H
#define XOS_ASM_ARCH_SPARC64_ENCODE_H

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
     * Use outgoing registers o0 and o1 without changing register windows.
     * The RETL delay slot normalizes the unsigned result with SRL o0,0,o0.
     */
    constexpr std::uint32_t kOps[] = {0x90020009, 0x90220009, 0x900a0009, 0x90120009, 0x901a0009};
    constexpr std::uint32_t kReturn[] = {0x81c3e008, 0x91322000};
    return WriteInstructions(operations, output, kOps, kReturn);
}
}

#endif
