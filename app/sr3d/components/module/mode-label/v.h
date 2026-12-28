/**
 * @file v.h
 * @brief Resolve the mode picker caption and icon.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_MODE_LABEL_V_H
#define APP_SR3D_COMPONENTS_MODULE_MODE_LABEL_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Select the active localized mode name.
 * @param mode Current workspace mode.
 * @return A static catalog key.
 */
[[nodiscard]] Key ModeTitle(Mode mode);

/**
 * @brief Resolve the mode glyph.
 * @param mode Current workspace mode.
 * @return A static SVG stem.
 */
[[nodiscard]] Key ModeIcon(Mode mode);

}

#endif
