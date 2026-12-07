/**
 * @file screen.h
 * @brief Describes a connected desktop display.
 */

#ifndef NXR_UI_PLATFORM_SCREEN_H
#define NXR_UI_PLATFORM_SCREEN_H

#include <cstdint>
#include <string>

namespace XOS::UI {

/**
 * @brief Reports one connected display in the backend's desktop coordinate space.
 * @details Desktop bounds are in points on AppKit and Wayland, and in pixels on Win32 and X11.
 */
struct Screen {
    /**
     * @brief Backend-local display ID, valid while the output stays connected.
     */
    std::uint64_t id_ = 0;

    /**
     * @brief Display name when available.
     */
    std::string name_;

    /**
     * @brief Left edge of this display in backend coordinates.
     */
    int x_ = 0;

    /**
     * @brief Top edge of this display in backend coordinates.
     */
    int y_ = 0;

    /**
     * @brief Display width in backend coordinates.
     */
    int width_ = 0;

    /**
     * @brief Display height in backend coordinates.
     */
    int height_ = 0;

    /**
     * @brief Physical pixels per UI point.
     */
    float scale_ = 1;

    /**
     * @brief Current refresh rate in hertz, or zero when unavailable.
     */
    float refresh_hz_ = 0;
};

}

#endif
