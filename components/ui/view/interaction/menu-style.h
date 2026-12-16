/**
 * @file menu-style.h
 * @brief Configures the presentation shared by all levels of a menu window.
 */

#ifndef NXR_UI_VIEW_INTERACTION_MENU_STYLE_H
#define NXR_UI_VIEW_INTERACTION_MENU_STYLE_H

#include "platform/render-mode.h"
#include "platform/window-appearance.h"

#include "include/core/SkColor.h"

#include <chrono>

namespace XOS::UI {

/**
 * @brief Menu geometry and colors in logical pixels and Skia sRGB.
 */
struct MenuStyle {
    /**
     * @brief Preferred menu width before clipping to the display work area.
     */
    float width_ = 220;

    /**
     * @brief Height of a selectable row in logical pixels.
     */
    float row_height_ = 30;

    /**
     * @brief Fill behind the menu rows.
     */
    SkColor background_ = SkColorSetRGB(250, 251, 253);

    /**
     * @brief Color of the panel's border and row separators.
     */
    SkColor border_ = SkColorSetRGB(207, 215, 227);

    /**
     * @brief Fill applied to the hovered row.
     */
    SkColor hover_ = SkColorSetRGB(224, 233, 246);

    /**
     * @brief Text and submenu indicators of actionable entries.
     */
    SkColor text_ = SkColorSetRGB(33, 42, 56);

    /**
     * @brief Text color for disabled entries.
     */
    SkColor disabled_text_ = SkColorSetRGB(137, 145, 159);

    /**
     * @brief Renderer requested by each independent menu window.
     */
    RenderMode render_mode_ = RenderMode::CPU;

    /**
     * @brief Leading checkmark and other selection indicators.
     */
    SkColor accent_ = 0xFF244C81;

    /**
     * @brief Whether the popup entrance and row hover use short visual transitions.
     */
    bool animate_ = true;

    /**
     * @brief Clearance for the first menu in logical pixels, from zero to 64.
     */
    float gap_ = 0;

    /**
     * @brief Hover dwell before switching submenu branches. Zero switches immediately.
     */
    std::chrono::milliseconds submenu_delay_{140};

    /**
     * @brief Caption size for every menu level in logical pixels.
     */
    float font_size_ = 13;

    /**
     * @brief Resolve a compact palette for the current native appearance.
     * @param appearance Effective appearance of the owning window.
     * @return Menu colors and logical dimensions.
     */
    [[nodiscard]] static MenuStyle FromAppearance(WindowAppearance appearance) noexcept;
};

}

#endif
