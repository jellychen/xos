/**
 * @file system-random.cc
 * @brief Implements system-backed random bytes, bits and integer ranges.
 */

#include "system-random.h"
#include "range.h"

namespace XOS::Common::Random {

/**
 * @brief Fill output from the operating system.
 * @param output Destination storage.
 * @return Entropy status.
 */
std::error_code SystemRandom::RandBytes(std::span<std::byte> output) const noexcept {
    return XOS::Common::FillRandomBytes(output);
}

/**
 * @brief Draw a floating-point fraction from system entropy.
 * @return Fraction or entropy error.
 */
Result<double, std::error_code> SystemRandom::Random() const noexcept {
    return XOS::Common::RandomDouble();
}

/**
 * @brief Draw up to one random unsigned word.
 * @param bits Number of bits requested.
 * @return Value or validation or entropy error.
 */
Result<std::uint64_t, std::error_code> SystemRandom::GetRandBits(unsigned bits) const noexcept {
    using Return = Result<std::uint64_t, std::error_code>;
    if (bits > 64) {
        return Return::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    if (!bits) {
        return Return::Success(0);
    }
    std::uint64_t value = 0;
    const auto    error = RandBytes(std::as_writable_bytes(std::span(&value, 1)));
    return error ? Return::Failure(error) : Return::Success(value >> (64 - bits));
}

/**
 * @brief Use platform entropy for an arbitrary-width integer buffer.
 * @param bits Number of random bits requested.
 * @param output Exact byte storage ordered least significant first.
 * @return Empty code or the validation or entropy error.
 */
std::error_code SystemRandom::GetRandBits(std::size_t bits, std::span<std::byte> output)
    const noexcept {
    const auto highBits = bits % 8;
    if (output.size() != bits / 8 + (highBits != 0)) {
        return std::make_error_code(std::errc::invalid_argument);
    }
    const auto error = RandBytes(output);
    if (!error && highBits) {
        output.back() &= static_cast<std::byte>((1U << highBits) - 1);
    }
    return error;
}

/**
 * @brief Draw an inclusive integer with unbiased system entropy.
 * @param low Lower bound.
 * @param high Upper bound.
 * @return Integer or an error.
 */
Result<std::int64_t, std::error_code> SystemRandom::RandInt(std::int64_t low, std::int64_t high)
    const noexcept {
    using Return = Result<std::int64_t, std::error_code>;
    if (high < low) {
        return Return::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    const auto count = static_cast<std::uint64_t>(high) - static_cast<std::uint64_t>(low) + 1;
    const auto value = count ? XOS::Common::RandomBelow(count) : GetRandBits(64);
    return value ? Return::Success(Detail::WithOffset(low, value.GetValue(), true))
                 : Return::Failure(value.GetError());
}

/**
 * @brief Draw a uniform signed arithmetic-range element.
 * @param start First value.
 * @param stop Exclusive endpoint.
 * @param step Nonzero spacing.
 * @return Integer or an error.
 */
Result<std::int64_t, std::error_code>
SystemRandom::RandRange(std::int64_t start, std::int64_t stop, std::int64_t step) const noexcept {
    using Return     = Result<std::int64_t, std::error_code>;
    const auto range = Detail::DescribeRange(start, stop, step);
    if (!range.count_) {
        return Return::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    const auto index = XOS::Common::RandomBelow(range.count_);
    return index ? Return::Success(
                       Detail::WithOffset(start, index.GetValue() * range.stride_, step > 0))
                 : Return::Failure(index.GetError());
}

/**
 * @brief Select an integer from zero to an exclusive endpoint.
 * @param stop Exclusive endpoint.
 * @return Integer or an error.
 */
Result<std::int64_t, std::error_code> SystemRandom::RandRange(std::int64_t stop) const noexcept {
    return RandRange(0, stop);
}

}  // namespace XOS::Common::Random
