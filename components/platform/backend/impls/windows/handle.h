/**
 * @file handle.h
 * @brief Owns a Windows kernel handle returned by the system.
 */

#ifndef NXR_PLATFORM_BACKEND_WINDOWS_HANDLE_H
#define NXR_PLATFORM_BACKEND_WINDOWS_HANDLE_H

#include <windows.h>

namespace XOS::Platform::Internal {

/**
 * @brief Owns a Windows kernel handle returned by the system.
 */
struct Handle {
    /**
     * @brief Takes ownership of a Windows handle for scoped cleanup.
     * @param value Handle to close at the end of the scope, or null for an empty owner.
     */
    explicit Handle(HANDLE value = nullptr) : value_(value) {
    }

    /**
     * @brief Takes ownership of a Windows handle for scoped cleanup.
     */
    Handle(const Handle&) = delete;

    /**
     * @brief Disallows replacing the native Windows handle by copy.
     */
    Handle& operator=(const Handle&) = delete;

    /**
     * @brief Kernel handle, possibly null or INVALID_HANDLE_VALUE.
     */
    HANDLE value_ = nullptr;

    /**
     * @brief Releases the native resource acquired by this scope.
     */
    ~Handle() {
        if (value_ && value_ != INVALID_HANDLE_VALUE) {
            CloseHandle(value_);
        }
    }
};

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_WINDOWS_HANDLE_H
