/**
 * @file v.h
 * @brief Render a packaged vector glyph.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_ICON_V_H
#define APP_SR3D_COMPONENTS_MODULE_ICON_V_H

#include "../base/base.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Render a packaged vector glyph.
 * @param icon Packaged SVG stem.
 * @param size Size in logical points.
 * @param foreground Theme glyph or an explicit ink over photographs.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node Icon(Key icon, float size = 17, SkColor foreground = CurrentPalette().glyph_);

}

#endif
