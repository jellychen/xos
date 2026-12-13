/**
 * @file encode.h
 * @brief Encodes x86-64 binary integer functions.
 */

#ifndef XOS_ASM_ARCH_X86_64_ENCODE_H
#define XOS_ASM_ARCH_X86_64_ENCODE_H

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
     * ENDBR permits indirect calls with CET. Copy the first argument into EAX,
     * then combine it with the second argument in a register or on the stack.
     */
    constexpr std::uint8_t kOps[] = {0x03, 0x2b, 0x23, 0x0b, 0x33};
#if defined(_WIN32) || defined(__CYGWIN__)
    constexpr std::uint8_t kEntry[]   = {0xf3, 0x0f, 0x1e, 0xfa, 0x89, 0xc8};
    constexpr std::uint8_t kOperand[] = {0xc2};
    constexpr std::uint8_t kReturn[]  = {0xc3};
    return WriteInstructions(operations, output, kOps, kReturn, kEntry, kOperand);
#else
    constexpr std::uint8_t kEntry[]   = {0xf3, 0x0f, 0x1e, 0xfa, 0x89, 0xf8};
    constexpr std::uint8_t kOperand[] = {0xc6};
    constexpr std::uint8_t kReturn[]  = {0xc3};
    return WriteInstructions(operations, output, kOps, kReturn, kEntry, kOperand);
#endif
}

}

#endif
