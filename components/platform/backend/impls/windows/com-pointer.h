/**
 * @file com-pointer.h
 * @brief Owns a single Windows COM interface reference.
 */

#ifndef NXR_PLATFORM_BACKEND_WINDOWS_COM_POINTER_H
#define NXR_PLATFORM_BACKEND_WINDOWS_COM_POINTER_H

#include <windows.h>

namespace XOS::Platform::Internal {

/**
 * @brief Owns one reference to a Windows COM interface.
 */
template <typename T>
struct ComPointer {
    /**
     * @brief Starts without an owned COM reference.
     */
    ComPointer() = default;

    /**
     * @brief Disallows duplicating ownership of the owned COM reference.
     */
    ComPointer(const ComPointer&) = delete;

    /**
     * @brief Disallows replacing the owned COM reference by copy.
     */
    ComPointer& operator=(const ComPointer&) = delete;

    /**
     * @brief Owned reference, initially empty for a native COM out parameter.
     */
    T* value_ = nullptr;

    /**
     * @brief Releases the owned COM reference if initialization succeeded.
     */
    ~ComPointer() {
        if (value_) {
            value_->Release();
        }
    }
};

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_WINDOWS_COM_POINTER_H
