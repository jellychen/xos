/**
 * @file proportional-scale.h
 * @brief Resolve a linked scale edit directly from the unrounded gesture baseline.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_DASHBOARD_PROPORTIONAL_SCALE_H
#define APP_SR3D_COMPONENTS_MODULE_DASHBOARD_PROPORTIONAL_SCALE_H

#include <array>
#include <cmath>
#include <limits>
#include <optional>

namespace XOS::Sr3d::Detail {

/**
 * @brief Preserve pre-existing anisotropy and reject unrepresentable sizes atomically.
 * @param original Exact scales captured before the first preview.
 * @param extents Object or group dimensions at unit scale.
 * @param axis Edited axis in XYZ order.
 * @param value Requested positive scale on this axis.
 * @return All three factors or no change when any factor would overflow or collapse.
 */
[[nodiscard]] inline std::optional<std::array<float, 3>> ProportionalScale(
    const std::array<float, 3>& original,
    const std::array<float, 3>& extents,
    int                         axis,
    float                       value) noexcept {
    if (axis < 0 || axis >= 3 || !(original[axis] > 0) || !(value > 0) || !std::isfinite(value)) {
        return {};
    }
    const double factor = double(value) / original[axis];
    auto         scaled = original;
    for (int i = 0; i < 3; ++i) {
        const double v = i == axis ? value : original[i] * factor;
        if (!(v >= std::numeric_limits<float>::min()) || v > std::numeric_limits<float>::max()) {
            return {};
        }
        scaled[i] = float(v);
        if (!std::isfinite(scaled[i] * extents[i])) {
            return {};
        }
    }
    return scaled;
}

}
#endif
