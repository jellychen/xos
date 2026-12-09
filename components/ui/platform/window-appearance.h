/**
 * @file window-appearance.h
 * @brief Describes appearance preferences resolved for a desktop window.
 */

#ifndef NXR_UI_PLATFORM_WINDOW_APPEARANCE_H
#define NXR_UI_PLATFORM_WINDOW_APPEARANCE_H

#include "include/core/SkColor.h"

namespace XOS::UI {

/**
 * @brief System appearance values used by custom-drawn controls.
 */
struct WindowAppearance {
    /**
     * @brief True when the platform prefers a dark appearance for this window.
     */
    bool dark_ = false;

    /**
     * @brief True when the platform requests stronger visual boundaries.
     */
    bool increased_contrast_ = false;

    /**
     * @brief Opaque sRGB tint for primary actions and keyboard focus.
     */
    SkColor accent_ = 0xFF1768D1;

    /**
     * @brief True when the platform requests less discretionary motion.
     */
    bool reduced_motion_ = false;

    /**
     * @brief Compare all appearance preferences.
     * @param other Window appearance to compare.
     * @return True when none of the preferences changed.
     */
    bool operator==(const WindowAppearance& other) const = default;
};

}

#endif
