/**
 * @file secure-random.h
 * @brief Obtains cryptographically secure bytes and numeric samples from the operating system.
 */

#ifndef COMMON_NUMERICS_SECURE_RANDOM_H
#define COMMON_NUMERICS_SECURE_RANDOM_H

#include "../types/result.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <system_error>

namespace XOS::Common {

/**
 * @brief Fill caller-owned storage directly with operating-system random bytes.
 * @param output Writable destination kept valid until the call returns.
 * @return Empty status on success, operation_not_supported if no secure source is available,
 *         or an I/O error. Empty storage always succeeds.
 * @details Safe to call from multiple threads with separate buffers. May block until the system
 *          randomness pool is initialized. Discard the entire output on failure.
 */
[[nodiscard]] std::error_code FillRandomBytes(std::span<std::byte> output) noexcept;

/**
 * @brief Sample the full unsigned 64-bit range.
 * @return Uniform value or a random-source error.
 */
[[nodiscard]] Result<std::uint64_t, std::error_code> RandomUint64() noexcept;

/**
 * @brief Sample the half-open integer range [0, limit) without modulo bias.
 * @param limit Positive exclusive upper bound.
 * @return Uniform value, invalid_argument for a zero limit, or a random-source error.
 */
[[nodiscard]] Result<std::uint64_t, std::error_code> RandomBelow(std::uint64_t limit) noexcept;

/**
 * @brief Sample uniformly from a closed signed 32-bit interval.
 * @param minimum Inclusive lower bound.
 * @param maximum Inclusive upper bound, at least minimum.
 * @return Uniform value, invalid_argument for a reversed interval, or a random-source error.
 */
[[nodiscard]] Result<std::int32_t, std::error_code> RandomIntInclusive(
    std::int32_t minimum,
    std::int32_t maximum) noexcept;

/**
 * @brief Sample a uniform binary64 fraction at its significand resolution in [0, 1).
 * @return Fraction or a random-source error.
 */
[[nodiscard]] Result<double, std::error_code> RandomDouble() noexcept;

/**
 * @brief Sample a uniform binary32 fraction at its significand resolution in [0, 1).
 * @return Fraction or a random-source error.
 */
[[nodiscard]] Result<float, std::error_code> RandomFloat() noexcept;

/**
 * @brief Return either Boolean value with equal probability.
 * @return Boolean sample or a random-source error.
 */
[[nodiscard]] Result<bool, std::error_code> RandomBool() noexcept;

}  // namespace XOS::Common

#endif  // COMMON_NUMERICS_SECURE_RANDOM_H
