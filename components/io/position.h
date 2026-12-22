/**
 * @file position.h
 * @brief Resolves checked nonnegative cursors for memory streams.
 */

#ifndef NXR_IO_POSITION_H
#define NXR_IO_POSITION_H

#include "types.h"

#include <algorithm>

namespace XOS::IO::Detail {

/**
 * @brief Apply a seek offset without overflowing the supported cursor range.
 * @param offset Signed movement.
 * @param origin Base for the movement.
 * @param position Current nonnegative cursor.
 * @param size Current nonnegative stream length.
 * @return Updated cursor or invalid_argument.
 */
[[nodiscard]] inline Result<std::int64_t> ResolvePosition(
    std::int64_t offset,
    SeekOrigin   origin,
    std::int64_t position,
    std::int64_t size) noexcept {
    std::int64_t base = 0;
    switch (origin) {
    case SeekOrigin::BEGIN:   break;
    case SeekOrigin::CURRENT: base = position; break;
    case SeekOrigin::END:     base = size; break;
    default:
        return Result<std::int64_t>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    if (offset < -base || offset > (std::numeric_limits<std::int64_t>::max)() - base) {
        return Result<std::int64_t>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    return Result<std::int64_t>::Success(base + offset);
}

/**
 * @brief Compute the new physical end of a write at a logical cursor.
 * @param position Nonnegative stream cursor.
 * @param size Number of elements to write.
 * @param limit Maximum container length.
 * @return End position if representable or a size error.
 */
[[nodiscard]] inline Result<std::size_t>
ResolveWriteEnd(std::int64_t position, std::size_t size, std::size_t limit) noexcept {
    const auto maxPosition = static_cast<std::uintmax_t>((std::numeric_limits<std::int64_t>::max)());
    const auto start       = static_cast<std::uintmax_t>(position);
    const auto maximum     = std::min<std::uintmax_t>(limit, maxPosition);
    if (start > maximum || size > maximum - start) {
        return Result<std::size_t>::Failure(std::make_error_code(std::errc::value_too_large));
    }
    return Result<std::size_t>::Success(static_cast<std::size_t>(start) + size);
}

}  // namespace XOS::IO::Detail

#endif  // NXR_IO_POSITION_H
