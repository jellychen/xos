/**
 * @file menu-style.cc
 * @brief Supplies compact menu colors for the active window appearance.
 */

#include "menu-style.h"

#include "view/attr/desktop-theme.h"

namespace XOS::UI {

/**
 * @brief Resolve menu text, dividers and hover fill for the current desktop.
 * @param appearance Current light, dark and contrast preferences.
 * @return Compact menu style with its default CPU renderer.
 */
MenuStyle MenuStyle::FromAppearance(WindowAppearance appearance) noexcept {
    MenuStyle style;
    style.row_height_ = 28;
    style.accent_     = GetDesktopMarkColor(appearance);
    style.animate_    = !appearance.reduced_motion_;
    if (appearance.dark_) {
        style.background_    = 0xFF303136;
        style.border_        = appearance.increased_contrast_ ? 0xFFA5A8B2 : 0xFF555762;
        style.hover_         = appearance.increased_contrast_ ? 0xFF375D91 : 0xFF385B87;
        style.text_          = 0xFFF2F2F6;
        style.disabled_text_ = 0xFFB5B7C2;
    } else {
        if (appearance.increased_contrast_) style.hover_ = 0xFF9CC9FF;
        style.border_ = appearance.increased_contrast_ ? 0xFF777B87 : 0xFFD4D7DF;
    }
    return style;
}

}
