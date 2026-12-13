/**
 * @file encode.h
 * @brief Encodes s390x binary integer functions.
 */

#ifndef XOS_ASM_ARCH_S390X_ENCODE_H
#define XOS_ASM_ARCH_S390X_ENCODE_H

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
     * AR/SR/NR/OR/XR r2,r3 followed by LLGFR r2,r2 and BR r14.
     */
    constexpr std::uint8_t kOps[]     = {0x1a, 0x1b, 0x14, 0x16, 0x17};
    constexpr std::uint8_t kOperand[] = {0x23};
    constexpr std::uint8_t kReturn[]  = {0xb9, 0x16, 0x00, 0x22, 0x07, 0xfe};
    return WriteInstructions(operations, output, kOps, kReturn, {}, kOperand);
}

}

#endif
