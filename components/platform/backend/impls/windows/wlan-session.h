/**
 * @file wlan-session.h
 * @brief Owns an active Native Wi-Fi service session.
 */

#ifndef NXR_PLATFORM_BACKEND_WINDOWS_WLAN_SESSION_H
#define NXR_PLATFORM_BACKEND_WINDOWS_WLAN_SESSION_H

#include <windows.h>
#include <wlanapi.h>

namespace XOS::Platform::Internal {

/**
 * @brief Holds the Native Wi-Fi service handle for one caller.
 */
struct WlanSession {
    /**
     * @brief Session handle transferred by WlanOpenHandle, or null before acquisition.
     */
    HANDLE handle_ = nullptr;

    /**
     * @brief Closes the Native Wi-Fi session if a handle was successfully acquired.
     */
    ~WlanSession() {
        if (handle_) {
            WlanCloseHandle(handle_, nullptr);
        }
    }
};

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_WINDOWS_WLAN_SESSION_H
