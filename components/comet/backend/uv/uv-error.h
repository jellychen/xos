/**
 * @file uv-error.h
 * @brief Converts libuv status codes to standard C++ errors.
 */

#ifndef XOS_COMET_BACKEND_UV_ERROR_H
#define XOS_COMET_BACKEND_UV_ERROR_H

#include <system_error>

namespace XOS::Comet::Detail {

/**
 * @brief Wrap a native I/O completion status.
 * @param status Libuv status, zero for success.
 * @return Portable comparison for common errors or the original libuv category.
 */
std::error_code UvError(int status) noexcept;

}  // namespace XOS::Comet::Detail

#endif
