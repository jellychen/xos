/**
 * @file m.h
 * @brief Resolve six named views independently of platform input and drawing.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_DASHBOARD_VIEW_WHEEL_M_H
#define APP_SR3D_COMPONENTS_MODULE_DASHBOARD_VIEW_WHEEL_M_H

#include <array>
#include <cmath>
#include <numbers>

namespace XOS::Sr3d::Detail {

/**
 * @brief Signed world axes clockwise from twelve o'clock in the Z-up workspace.
 */
inline constexpr std::array kWheelAxes = {3, 2, 1, -3, -2, -1};

/**
 * @brief Resolve a marking gesture, including movement beyond the visible rim.
 * @param x Rightward displacement from the wheel center in points.
 * @param y Downward displacement from the wheel center in points.
 * @param previous Previous sector index, or -1 for a neutral gesture.
 * @return Clockwise sector index or -1 inside the cancellation area.
 */
[[nodiscard]] inline int WheelSector(float x, float y, int previous) noexcept {
    if (!std::isfinite(x) || !std::isfinite(y) || std::hypot(x, y) < 52.f) {
        return -1;
    }
    const float angle = std::atan2(x, -y) * 180.f / std::numbers::pi_v<float>;
    /*
     * A two-degree margin prevents flicker where adjacent sectors meet.
     */
    if (previous >= 0 && previous < 6 &&
        std::abs(std::remainder(angle - 60.f * previous, 360.f)) < 32.f) {
        return previous;
    }
    return static_cast<int>((angle + 390.f) / 60.f) % 6;
}

}

#endif
