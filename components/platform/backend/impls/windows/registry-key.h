/**
 * @file registry-key.h
 * @brief Owns an open Windows registry key.
 */

#ifndef NXR_PLATFORM_BACKEND_WINDOWS_REGISTRY_KEY_H
#define NXR_PLATFORM_BACKEND_WINDOWS_REGISTRY_KEY_H

#include <windows.h>

namespace XOS::Platform::Internal {

/**
 * @brief Owns an open Windows registry key.
 */
struct RegistryKey {
    /**
     * @brief Creates an empty registry-key owner ready to receive an opened key.
     */
    RegistryKey() = default;

    /**
     * @brief Creates an empty registry-key owner ready to receive an opened key.
     */
    RegistryKey(const RegistryKey&) = delete;

    /**
     * @brief Disallows replacing the open Windows registry key by copy.
     */
    RegistryKey& operator=(const RegistryKey&) = delete;

    /**
     * @brief Key returned by a successful registry call.
     */
    HKEY value_ = nullptr;

    /**
     * @brief Releases the native resource acquired by this scope.
     */
    ~RegistryKey() {
        if (value_) {
            RegCloseKey(value_);
        }
    }
};

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_WINDOWS_REGISTRY_KEY_H
