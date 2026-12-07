/**
 * @file result.h
 * @brief Shares constructors for platform and C runtime errors.
 */

#ifndef NXR_OS_BACKEND_DETAIL_RESULT_H
#define NXR_OS_BACKEND_DETAIL_RESULT_H

#include "../../result.h"

#include <cerrno>

namespace XOS::OS::Detail {

/**
 * @brief Return the standard unavailable-operation error.
 * @tparam T Operation result type.
 * @return An unsupported result.
 */
template <class T>
[[nodiscard]] Result<T> Unsupported() noexcept {
    return Result<T>::Failure(std::make_error_code(std::errc::operation_not_supported));
}

/**
 * @brief Capture the last C runtime failure.
 * @return The native error, or a generic I/O error when the runtime did not set errno.
 */
[[nodiscard]] inline std::error_code ErrnoError() noexcept {
    const int code = errno;
    return code ? std::error_code(code, std::generic_category())
                : std::make_error_code(std::errc::io_error);
}

/**
 * @brief Translate a zero-on-success C runtime return value.
 * @param status Zero on success, with errno set on failure.
 * @return Success or the current C runtime error.
 */
[[nodiscard]] inline Result<void> CheckStatus(int status) noexcept {
    return status == 0 ? Result<void>::Success() : Result<void>::Failure(ErrnoError());
}

}  // namespace XOS::OS::Detail

#endif  // NXR_OS_BACKEND_DETAIL_RESULT_H
