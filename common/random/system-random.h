/**
 * @file system-random.h
 * @brief Adapts the platform entropy source to the basic random API.
 */

#ifndef COMMON_RANDOM_SYSTEM_RANDOM_H
#define COMMON_RANDOM_SYSTEM_RANDOM_H

#include "../numerics/secure-random.h"

namespace XOS::Common::Random {

/**
 * @brief Stateless random generator backed directly by the operating system.
 */
class SystemRandom final {
public:

    /**
     * @brief Fill caller storage with system random bytes.
     * @param output Bytes to fill.
     * @return Empty status or the entropy error.
     */
    [[nodiscard]] std::error_code RandBytes(std::span<std::byte> output) const noexcept;

    /**
     * @brief Draw a 53-bit uniform fraction.
     * @return Fraction in [0, 1) or an entropy error.
     */
    [[nodiscard]] Result<double, std::error_code> Random() const noexcept;

    /**
     * @brief Draw no more than 64 bits from the system entropy source.
     * @param bits Number of bits from zero to 64.
     * @return Random unsigned value or a width or entropy error.
     */
    [[nodiscard]] Result<std::uint64_t, std::error_code> GetRandBits(unsigned bits) const noexcept;

    /**
     * @brief Fill the little-endian representation of a variable-width random integer.
     * @param bits Requested number of bits.
     * @param output Exact rounded-up byte count. Unused high bits are cleared.
     * @return Empty status or the validation or entropy error.
     */
    [[nodiscard]] std::error_code GetRandBits(std::size_t bits, std::span<std::byte> output)
        const noexcept;

    /**
     * @brief Draw a uniform integer inside inclusive bounds.
     * @param low Lower bound.
     * @param high Upper bound.
     * @return Uniform integer or an error.
     */
    [[nodiscard]] Result<std::int64_t, std::error_code> RandInt(std::int64_t low, std::int64_t high)
        const noexcept;

    /**
     * @brief Draw an integer from a signed arithmetic range.
     * @param start First value.
     * @param stop Exclusive endpoint.
     * @param step Range spacing.
     * @return Uniform integer or an error.
     */
    [[nodiscard]] Result<std::int64_t, std::error_code>
    RandRange(std::int64_t start, std::int64_t stop, std::int64_t step = 1) const noexcept;

    /**
     * @brief Draw an integer from zero to an exclusive endpoint.
     * @param stop Positive exclusive endpoint.
     * @return Uniform integer or an error.
     */
    [[nodiscard]] Result<std::int64_t, std::error_code> RandRange(std::int64_t stop) const noexcept;
};

}  // namespace XOS::Common::Random

#endif  // COMMON_RANDOM_SYSTEM_RANDOM_H
