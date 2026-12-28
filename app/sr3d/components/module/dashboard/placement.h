/**
 * @file placement.h
 * @brief Resolve millimetre displacement from the original handle contact.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_DASHBOARD_PLACEMENT_H
#define APP_SR3D_COMPONENTS_MODULE_DASHBOARD_PLACEMENT_H

#include <array>
#include <cmath>

namespace XOS::Sr3d::Detail {

/**
 * @brief Preserve the constrained direction even on rotated local axes or the screen plane.
 * @param origin Unrounded start of the drag.
 * @param target Current unrestricted handle position.
 * @return Position at the nearest whole millimetre of travel.
 */
[[nodiscard]] inline std::array<float, 3> SnapTravel(
    const std::array<float, 3>& origin,
    const std::array<float, 3>& target) noexcept {
    const auto dx     = target[0] - origin[0];
    const auto dy     = target[1] - origin[1];
    const auto dz     = target[2] - origin[2];
    const auto length = std::hypot(dx, dy, dz);
    if (!(length >= .5f) || !std::isfinite(length)) {
        return origin;
    }
    const float scale = std::round(length) / length;
    return {origin[0] + dx * scale, origin[1] + dy * scale, origin[2] + dz * scale};
}

}
#endif
