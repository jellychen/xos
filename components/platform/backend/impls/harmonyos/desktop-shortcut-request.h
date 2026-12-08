/**
 * @file desktop-shortcut-request.h
 * @brief Owns the name and optional completion passed to the HarmonyOS launcher host.
 */

#ifndef NXR_PLATFORM_BACKEND_HARMONYOS_DESKTOP_SHORTCUT_REQUEST_H
#define NXR_PLATFORM_BACKEND_HARMONYOS_DESKTOP_SHORTCUT_REQUEST_H

#include "../../desktop/desktop-shortcut-presence-callback.h"

namespace XOS::Platform::Internal {

/**
 * @brief Carries one creation or presence request through the ArkTS queue.
 */
struct DesktopShortcutRequest {
    /**
     * @brief Owned UTF-8 shortcut name.
     */
    std::string name_;
    /**
     * @brief Set for presence requests and consumed at completion.
     */
    DesktopShortcutPresenceCallback completion_;
};

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_HARMONYOS_DESKTOP_SHORTCUT_REQUEST_H
