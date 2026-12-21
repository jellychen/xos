/**
 * @file screen.h
 * @brief Stable value snapshot of a desktop output, safe to retain after hotplug.
 */

#ifndef NXR_RENDER_PLATFORM_SHELL_SCREEN_H
#define NXR_RENDER_PLATFORM_SHELL_SCREEN_H

#include <cstdint>
#include <string>

namespace XOS::Nerion {

/**
 * @brief Desktop coordinates are points on macOS/Wayland and physical pixels on Win32/X11.
 */
struct DesktopScreen {
    /**
     * @brief Session-local output identity.
     */
    std::uint64_t id_{};

    /**
     * @brief Human-readable display name when available.
     */
    std::string name_;

    /**
     * @brief Left edge in desktop coordinates.
     */
    int x_{};

    /**
     * @brief Top edge in desktop coordinates.
     */
    int y_{};

    /**
     * @brief Width in desktop coordinates.
     */
    int width_{};

    /**
     * @brief Height in desktop coordinates.
     */
    int height_{};

    /**
     * @brief Physical pixels per logical unit.
     */
    float scale_{1};

    /**
     * @brief Reported mode frequency (or maximum on AppKit), zero when unknown.
     */
    float refresh_hz_{};
};

}

#endif
