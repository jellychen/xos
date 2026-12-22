/**
 * @file types.h
 * @brief Defines native I/O results, byte buffers, and cursor origins.
 */

#ifndef NXR_IO_TYPES_H
#define NXR_IO_TYPES_H

#include "common/types/result.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <system_error>
#include <vector>

namespace XOS::IO {

/**
 * @brief Holds a successful result or a portable or native I/O error.
 * @tparam T Success payload.
 */
template <class T>
using Result = XOS::Common::Result<T, std::error_code>;

/**
 * @brief Owns binary data.
 */
using Bytes = std::vector<std::byte>;

/**
 * @brief Retains progress even if a later part of the same transfer failed.
 */
struct Transfer {
    /**
     * @brief Number of bytes, or code points for text writes, consumed by the operation.
     */
    std::size_t count_ = 0;

    /**
     * @brief Terminal status. A clear error with zero bytes on a nonempty read indicates EOF.
     */
    std::error_code error_;
};

/**
 * @brief Base for signed seek offsets.
 */
enum class SeekOrigin {
    BEGIN,    ///< Beginning of the stream.
    CURRENT,  ///< Current logical cursor.
    END,      ///< End of the stream.
};

/**
 * @brief Default capacity of buffered binary streams in bytes.
 */
inline constexpr std::size_t kDefaultBufferSize = 128 * 1024;

/**
 * @brief Size sentinel for reading through EOF.
 */
inline constexpr std::size_t kReadAll = (std::numeric_limits<std::size_t>::max)();

/**
 * @brief Check for an operation unsupported by the stream.
 * @param error Reported stream status.
 * @return True if the stream does not implement the operation.
 */
[[nodiscard]] inline bool IsUnsupported(const std::error_code& error) noexcept {
    return error == std::errc::operation_not_supported || error == std::errc::not_supported ||
           error == std::errc::function_not_supported;
}

/**
 * @brief Check whether a non-blocking operation should be retried.
 * @param error Reported stream status.
 * @return True when the operation would block.
 */
[[nodiscard]] inline bool WouldBlock(const std::error_code& error) noexcept {
    return error == std::errc::operation_would_block ||
           error == std::errc::resource_unavailable_try_again;
}

}  // namespace XOS::IO

#endif  // NXR_IO_TYPES_H
