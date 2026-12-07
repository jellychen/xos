/**
 * @file orthographic.cc
 * @brief Validates the world-unit bounds of an orthographic camera.
 */

#include "orthographic.h"

#include <cmath>
#include <numeric>
#include <stdexcept>

namespace XOS::Nerion {

/**
 * @brief Configures the orthographic volume using the Three.js argument order.
 * @param left Left edge in camera space.
 * @param right Right edge, greater than left.
 * @param top Top edge, greater than bottom.
 * @param bottom Bottom edge in camera space.
 * @param nearPlane Near clip distance along the view axis, zero or positive.
 * @param farPlane Far clip distance along the view axis, greater than nearPlane.
 */
OrthographicCamera::OrthographicCamera(
    float left,
    float right,
    float top,
    float bottom,
    float nearPlane,
    float farPlane)
    : Camera(nearPlane, farPlane, true), bounds_{left, right, bottom, top} {
    if (!(left < right && bottom < top) || !std::isfinite(right - left) ||
        !std::isfinite(top - bottom)) {
        throw std::invalid_argument("Invalid orthographic camera bounds");
    }
}

/**
 * @brief Apply zoom around the center of the authored bounds, then select the active tile.
 * @param aspect View aspect ratio, unused by this fixed volume.
 * @return Zoomed left, right, bottom and top bounds.
 */
std::array<float, 4> OrthographicCamera::Bounds(float) const noexcept {
    const auto [left, right, bottom, top] = bounds_;
    // Keep authored bounds exact when no zoom was requested.
    if (Zoom() == 1) {
        return CropViewBounds({left, right, bottom, top});
    }
    const double centerX                  = std::midpoint(double(left), double(right));
    const double centerY                  = std::midpoint(double(bottom), double(top));
    const double halfX                    = (double(right) - left) / (2.0 * Zoom());
    const double halfY                    = (double(top) - bottom) / (2.0 * Zoom());
    return CropViewBounds({centerX - halfX, centerX + halfX, centerY - halfY, centerY + halfY});
}

}  // namespace XOS::Nerion
