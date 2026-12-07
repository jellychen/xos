/**
 * @file crt-descriptor.h
 * @brief Provides scoped Windows CRT invalid-parameter handling.
 */

#ifndef NXR_OS_BACKEND_WINDOWS_CRT_DESCRIPTOR_H
#define NXR_OS_BACKEND_WINDOWS_CRT_DESCRIPTOR_H

#include "../detail/result.h"

#include <cerrno>
#include <cstdint>
#include <cstdlib>

#include <io.h>
#include <windows.h>

#if defined(__MINGW32__) && defined(_UCRT)
// MinGW headers may omit this function even when the Universal CRT exports it.
extern "C" __declspec(dllimport)
_invalid_parameter_handler __cdecl _set_thread_local_invalid_parameter_handler(
    _invalid_parameter_handler);
#endif

namespace XOS::OS::Detail {

/**
 * @brief Make CRT validation return an error for an invalid descriptor on this thread.
 * @tparam Operation Non-throwing Windows CRT operation.
 * @param operation CRT call to execute while a thread-local handler is installed.
 * @return The CRT call's return value.
 */
template <class Operation>
auto WithInvalidParameterHandler(Operation&& operation) noexcept {
#if !defined(__MINGW32__) || defined(_UCRT)
    const auto previous = ::_set_thread_local_invalid_parameter_handler(
        [](const wchar_t*, const wchar_t*, const wchar_t*, unsigned, std::uintptr_t) {});
    const auto result = operation();
    const auto error  = errno;
    ::_set_thread_local_invalid_parameter_handler(previous);
    errno = error;
    return result;
#else
    // The legacy system CRT reports argument errors directly.
    return operation();
#endif
}

/**
 * @brief Borrow the Windows handle underlying an open CRT descriptor.
 * @param fd Borrowed descriptor.
 * @return Borrowed handle or a CRT error.
 */
[[nodiscard]] inline Result<HANDLE> GetDescriptorHandle(int fd) noexcept {
    const auto handle = WithInvalidParameterHandler([fd] { return ::_get_osfhandle(fd); });
    if (handle == -1 || handle == -2) {
        return Result<HANDLE>::Failure(std::make_error_code(std::errc::bad_file_descriptor));
    }
    return Result<HANDLE>::Success(reinterpret_cast<HANDLE>(handle));
}

}  // namespace XOS::OS::Detail

#endif  // NXR_OS_BACKEND_WINDOWS_CRT_DESCRIPTOR_H
