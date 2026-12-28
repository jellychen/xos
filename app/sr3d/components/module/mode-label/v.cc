/**
 * @file v.cc
 * @brief Resolve the mode picker caption and icon.
 */

#include "v.h"
#include <array>

namespace XOS::Sr3d::Detail {

/**
 * @brief Select the active localized mode name.
 * @param mode Current workspace mode.
 * @return A static catalog key.
 */
Key ModeTitle(Mode mode) {
    return std::array{"@objectMode", "@editing", "@sculpt", "@render"}.at(static_cast<int>(mode));
}

/**
 * @brief Resolve the mode glyph.
 * @param mode Current workspace mode.
 * @return A static SVG stem.
 */
Key ModeIcon(Mode mode) {
    return std::array{"box", "mesh", "brush", "aperture"}.at(static_cast<int>(mode));
}

}
