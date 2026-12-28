/**
 * @file light-source.h
 * @brief Convert document lamp units into Nerion source parameters.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_DASHBOARD_LIGHT_SOURCE_H
#define APP_SR3D_COMPONENTS_MODULE_DASHBOARD_LIGHT_SOURCE_H

#include "app/sr3d/model/lamp.h"
#include "components/nerion/renderable/light-source.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace XOS::Sr3d::Detail::LightUnits {

/**
 * @brief Convert degrees to radians for the renderer.
 */
inline constexpr float kDegree = std::numbers::pi_v<float> / 180.f;

/**
 * @brief Convert UI swatches to linear radiance.
 * @param color Packed sRGB channels.
 * @return Straight linear RGBA.
 */
[[nodiscard]] inline Nerion::Color Tint(int color) {
    const auto linear = [](int value) {
        const float c = (value & 255) / 255.f;
        return c <= .04045f ? c / 12.92f : std::pow((c + .055f) / 1.055f, 2.4f);
    };
    return {linear(color >> 16), linear(color >> 8), linear(color), 1};
}

/**
 * @brief Translate the Z-up orbit into a stable world light at creation scale.
 * @param lamp Document parameters. The radius is independent of camera zoom.
 * @return Aimed source calibrated once at creation and attenuated by Nerion thereafter.
 */
[[nodiscard]] inline Nerion::LightSource Source(const Lamp& lamp) {
    using Kind = Nerion::LightSource::Kind;
    constexpr std::array kinds{Kind::POINT, Kind::SPOT, Kind::DIRECTIONAL, Kind::AREA};
    const float          a = lamp.azimuth_ * kDegree;
    const float          e = lamp.elevation_ * kDegree;
    const auto& [x, y, z]  = lamp.target_;
    const float r          = lamp.distance_;
    const float d          = r * std::cos(e);
    return {
        .kind_      = kinds[lamp.kind_],
        .position_  = {x + d * std::cos(a), y + d * std::sin(a), z + r * std::sin(e)},
        .target_    = {                  x,                   y,                   z},
        .color_     = Tint(lamp.color_),
        .intensity_ = lamp.energy_ * .018f *
                      (lamp.kind_ == Lamp::DIRECTIONAL ? 1.f
                       : lamp.kind_ == Lamp::AREA      ? 3.f
                                                       : lamp.Reference() * lamp.Reference()),
        .cone_   = lamp.angle_ * kDegree,
        .width_  = float(lamp.width_),
        .height_ = float(lamp.height_)
    };
}

/**
 * @brief Convert a Transformer translation into a Z-up orbit without moving the aim.
 * @param lamp Original lamp with a fixed target and photometric reference.
 * @param position Requested world position in millimeters.
 * @return Updated lamp, or the original on a no-op or a singular targeting vector.
 */
[[nodiscard]] inline Lamp Translated(const Lamp& lamp, const Nerion::Vec3& position) {
    const auto start = Source(lamp).position_;
    if (position.x_ == start.x_ && position.y_ == start.y_ && position.z_ == start.z_) {
        return lamp;
    }

    /*
     * Retain azimuth at a pole so a purely vertical translation cannot spin the light.
     */
    const auto& [x, y, z]  = lamp.target_;
    const float dx         = position.x_ - x;
    const float dy         = position.y_ - y;
    const float dz         = position.z_ - z;
    const float horizontal = std::hypot(dx, dy);
    const float distance   = std::hypot(horizontal, dz);
    if (!(distance >= .01f && distance <= 1.e8f)) {
        return lamp;
    }
    auto result = lamp;
    if (horizontal > 1.e-7f * distance) {
        result.azimuth_ = std::clamp(std::atan2(dy, dx) / kDegree, -180.f, 180.f);
    }
    result.elevation_ = std::clamp(std::atan2(dz, horizontal) / kDegree, -90.f, 90.f);
    result.distance_  = distance;
    result.reference_ = distance == lamp.Reference() ? 0.f : lamp.Reference();
    return result;
}
}
#endif
