/**
 * @file host-double.h
 * @brief Expose the native binary64 entry point for CPU math.
 */

#ifndef PARALLIX_CORE_HOST_DOUBLE_H
#define PARALLIX_CORE_HOST_DOUBLE_H

#include <cstdint>

namespace XOS::Parallix::Detail {

/**
 * @brief Evaluate a binary64 call using raw words as required by the asm ABI.
 * @param a First operand bits.
 * @param b Second operand bits or zero for a unary function.
 * @param c Third operand bits for fused multiply-add, zero otherwise.
 * @param operation Validated binary64 opcode.
 * @return Result bits, with no numeric conversion of the payload.
 */
[[nodiscard]] std::uint64_t
HostDouble(std::uint64_t a, std::uint64_t b, std::uint64_t c, std::uint64_t operation) noexcept;

}  // namespace XOS::Parallix::Detail

#endif
