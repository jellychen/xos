/**
 * @file window-glass-options.h
 * @brief Configure native glass and per-activation tint colors.
 */

#ifndef XOS_UI_BACKEND_WINDOW_GLASS_OPTIONS_H
#define XOS_UI_BACKEND_WINDOW_GLASS_OPTIONS_H

#include "include/core/SkColor.h"
#include <optional>

namespace XOS::UI {

/**
 * @brief Client tint over an installed GLASS material. Alpha controls coverage, not blur radius.
 */
struct WindowGlassOptions {
    /**
     * @brief Whether the native host should request a translucent backdrop.
     */
    bool enabled_ = true;

    /**
     * @brief Tint applied to an active glass window.
     */
    std::optional<SkColor> tint_;

    /**
     * @brief Tint used when the window loses activation.
     */
    std::optional<SkColor> inactive_tint_;

    /**
     * @brief Compare the stored values for equality.
     * @return True when both values compare equal.
     */
    bool operator==(const WindowGlassOptions&) const = default;
};

}  // namespace XOS::UI

#endif  // XOS_UI_BACKEND_WINDOW_GLASS_OPTIONS_H
