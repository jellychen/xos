/**
 * @file win32-accent-policy.h
 * @brief Describe the legacy Win32 acrylic policy passed to the composition service.
 */

#ifndef XOS_UI_BACKEND_PLATFORM_WINDOWS_WIN32_ACCENT_POLICY_H
#define XOS_UI_BACKEND_PLATFORM_WINDOWS_WIN32_ACCENT_POLICY_H

#include <windows.h>

namespace XOS::UI::Detail {

/**
 * @brief Describe the legacy Win32 acrylic policy passed to the composition service.
 */
struct AccentPolicy {
    /**
     * @brief Current lifecycle or interaction state used by subsequent updates.
     */
    int state_;

    /**
     * @brief Additional options passed to the Windows accent API.
     */
    DWORD flags_;

    /**
     * @brief Color applied when compositing the content.
     */
    DWORD tint_;

    /**
     * @brief Native animation identifier for accent transitions.
     */
    int animation_;
};

}  // namespace XOS::UI::Detail

#endif  // XOS_UI_BACKEND_PLATFORM_WINDOWS_WIN32_ACCENT_POLICY_H
