/**
 * @file x11-display.h
 * @brief Identifies local X11 desktops that can expose system-wide input services.
 */

#ifndef NXR_PLATFORM_BACKEND_LINUX_X11_DISPLAY_H
#define NXR_PLATFORM_BACKEND_LINUX_X11_DISPLAY_H

#include <cstdlib>
#include <string_view>

namespace XOS::Platform::Internal {

/**
 * @brief Detects Wayland even when XWayland exposes a DISPLAY variable.
 * @return True when the session or a display socket identifies Wayland.
 */
inline bool HasWaylandSession() {
    const char* session       = std::getenv("XDG_SESSION_TYPE");
    const char* wayland       = std::getenv("WAYLAND_DISPLAY");
    const char* waylandSocket = std::getenv("WAYLAND_SOCKET");
    return (session && std::string_view(session) == "wayland") || (wayland && *wayland) ||
           (waylandSocket && *waylandSocket);
}

/**
 * @brief Checks whether this local X11 session can provide system-wide input services.
 * @return False for Wayland, remote displays and headless sessions.
 */
inline bool HasLocalX11() {
    if (HasWaylandSession()) {
        return false;
    }
    const char* display = std::getenv("DISPLAY");
    if (!display) {
        return false;
    }
    const std::string_view name(display);
    return name.starts_with(":") || name.starts_with("unix:") || name.starts_with("unix/:");
}

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_LINUX_X11_DISPLAY_H
