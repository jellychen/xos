/**
 * @file display.h
 * @brief Native display snapshot values.
 */

#ifndef XOS_RAF_DISPLAY_H
#define XOS_RAF_DISPLAY_H

#include <cstdint>

namespace XOS::Animation {

/**
 * @brief Opaque output identity valid for the current display configuration.
 */
using DisplayId = std::uintptr_t;

/**
 * @brief Describes one output in native desktop coordinates. Refresh after topology changes.
 */
struct Display {
    /**
     * @brief Output identity.
     */
    DisplayId id_ = 0;

    /**
     * @brief Desktop origin in logical units along the native axes.
     */
    int x_ = 0, y_ = 0;

    /**
     * @brief Logical width and height in desktop units.
     */
    int width_ = 0, height_ = 0;

    /**
     * @brief Pixels per logical unit or zero if unavailable.
     */
    double scale_ = 0;

    /**
     * @brief Reported nominal or maximum refresh in hertz or zero if unknown.
     */
    double refresh_hz_ = 0;

    /**
     * @brief True for a known primary display.
     */
    bool primary_ = false;
};

}

#endif
