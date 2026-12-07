/**
 * @file status-error.h
 * @brief Translates native Windows status failures to the shared error contract.
 */

#ifndef NXR_PLATFORM_BACKEND_WINDOWS_STATUS_ERROR_H
#define NXR_PLATFORM_BACKEND_WINDOWS_STATUS_ERROR_H

#include "../../status-internal.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace XOS::Platform::Internal {

/**
 * @brief Distinguishes permission failures from unavailable native Windows providers.
 * @param code Native error code or HRESULT returned by the status operation.
 * @return The portable category and the operating system diagnostic.
 */
inline Error WindowsStatusError(DWORD code) {
    const bool denied = code == ERROR_ACCESS_DENIED || code == ERROR_PRIVILEGE_NOT_HELD ||
                        code == static_cast<DWORD>(E_ACCESSDENIED) ||
                        code == static_cast<DWORD>(HRESULT_FROM_WIN32(ERROR_PRIVILEGE_NOT_HELD));
    const auto category = denied ? ErrorCode::PERMISSION_DENIED : ErrorCode::UNAVAILABLE;
    return {category, std::error_code(static_cast<int>(code), std::system_category()).message()};
}

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_WINDOWS_STATUS_ERROR_H
