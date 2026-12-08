/**
 * @file menu-style.h
 * @brief Configures the presentation shared by all levels of a menu window.
 */

#ifndef NXR_UI_VIEW_CONTAINER_MENU_STYLE_H
#define NXR_UI_VIEW_CONTAINER_MENU_STYLE_H

#include "../../platform/render-mode.h"

#include "include/core/SkColor.h"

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
};

}

#endif
