/**
 * @file zoom-scale.h
 * @brief Keep the precision slider sensitive around the default view at large zoom ranges.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_ORBIT_ZOOM_SCALE_H
#define APP_SR3D_COMPONENTS_MODULE_ORBIT_ZOOM_SCALE_H

#include <algorithm>
#include <cmath>

namespace XOS::Sr3d::Detail {

/**
 * @brief Expand the useful middle range while keeping the full lens travel accessible.
 * @param zoom Logarithmic lens fraction from far to near.
 * @return Thumb position with 100 percent exactly centered.
 */
[[nodiscard]] inline float ZoomThumb(float zoom) noexcept {
    return .5f + .5f * std::asinh(6.f * (2 * zoom - 1)) / std::asinh(6.f);
}

/**
 * @brief Invert the precision slider without changing the wheel's response.
 * @param thumb Position on the slider track.
 * @return Logarithmic lens fraction with exact stops at both ends.
 */
[[nodiscard]] inline float ZoomFromThumb(float thumb) noexcept {
    if (thumb <= 0 || thumb >= 1) {
        return std::clamp(thumb, 0.f, 1.f);
    }
    return .5f + std::sinh((2 * thumb - 1) * std::asinh(6.f)) / 12.f;
}

}

#endif
