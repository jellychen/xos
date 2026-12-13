/**
 * @file display.h
 * @brief Native display presentation rectangles.
 */

#ifndef MINIOS_ABI_DISPLAY_H
#define MINIOS_ABI_DISPLAY_H

#include <stdint.h>

namespace XOS::MiniOS::Abi {

/**
 * @brief Maximum number of output descriptors in one graphical input wait.
 */
constexpr unsigned kDisplayWakeDescriptors = 4;

/**
 * @brief Geometry of one packed XRGB8888 update in screen pixel coordinates.
 */
struct DisplayRegion {
    /**
     * @brief Horizontal origin in pixels.
     */
    uint32_t x_;

    /**
     * @brief Vertical origin in pixels.
     */
    uint32_t y_;

    /**
     * @brief Row size in pixels.
     */
    uint32_t width_;

    /**
     * @brief Number of source rows.
     */
    uint32_t height_;
};

static_assert(sizeof(DisplayRegion) == 16);

}  // namespace XOS::MiniOS::Abi

#endif
