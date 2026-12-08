/**
 * @file range.h
 * @brief Shares overflow-safe arithmetic for signed integer random ranges.
 */

#ifndef COMMON_RANDOM_RANGE_H
#define COMMON_RANDOM_RANGE_H

#include <bit>
#include <cstdint>

namespace XOS::Common::Random::Detail {

/**
 * @brief Unsigned size and stride for a signed range.
 */
struct Range {
    /**
     * @brief Number of sampleable values before the exclusive endpoint.
     */
    std::uint64_t count_;

    /**
     * @brief Unsigned magnitude of the signed step, including the minimum signed value.
     */
    std::uint64_t stride_;
};

/**
 * @brief Count an exclusive-end range without signed overflow.
 * @param start First possible value.
 * @param stop Exclusive endpoint.
 * @param step Nonzero signed increment.
 * @return Unsigned range dimension, with zero count for an empty or invalid range.
 */
inline Range DescribeRange(std::int64_t start, std::int64_t stop, std::int64_t step) {
    if ((step > 0 && start >= stop) || (step < 0 && start <= stop) || step == 0) {
        return {0, 0};
    }
    const auto a         = static_cast<std::uint64_t>(start);
    const auto b         = static_cast<std::uint64_t>(stop);
    const auto increment = static_cast<std::uint64_t>(step);
    const auto distance  = step > 0 ? b - a : a - b;
    const auto stride    = step > 0 ? increment : 0 - increment;
    return {1 + (distance - 1) / stride, stride};
}

/**
 * @brief Map a checked unsigned offset to a signed two's-complement value.
 * @param start Range origin.
 * @param distance Offset from the origin.
 * @param forward True to add the distance, false to subtract.
 * @return Value inside the validated range.
 */
inline std::int64_t WithOffset(std::int64_t start, std::uint64_t distance, bool forward) {
    const auto origin = static_cast<std::uint64_t>(start);
    return std::bit_cast<std::int64_t>(forward ? origin + distance : origin - distance);
}

}  // namespace XOS::Common::Random::Detail

#endif  // COMMON_RANDOM_RANGE_H
