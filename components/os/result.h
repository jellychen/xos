/**
 * @file result.h
 * @brief Defines the typed result shared by system operations.
 */

#ifndef NXR_OS_RESULT_H
#define NXR_OS_RESULT_H

#include "common/types/result.h"

#include <system_error>

namespace XOS::OS {

/**
 * @brief Owns a successful value or a native error code.
 * @tparam T Value type, or void for operations without a value.
 */
template <class T>
using Result = XOS::Common::Result<T, std::error_code>;

/**
 * @brief Test whether a platform or the current filesystem lacks the requested operation.
 * @param error Error returned by this component.
 * @return True for an unsupported operation, including an unimplemented system call.
 */
[[nodiscard]] inline bool IsUnsupported(const std::error_code& error) noexcept {
    return error == std::errc::operation_not_supported || error == std::errc::not_supported ||
           error == std::errc::function_not_supported;
}

}  // namespace XOS::OS

#endif  // NXR_OS_RESULT_H
