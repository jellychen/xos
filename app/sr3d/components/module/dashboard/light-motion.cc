/**
 * @file light-motion.cc
 * @brief Evaluate non-positional lamp controls from a frozen pointer-down snapshot.
 */
#include "light-motion.h"
#include "light-source.h"
#include "placement.h"
#include "components/nerion/scene/camera/axes.h"

#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::Sr3d::Detail {

/**
 * @brief Resolve screen axes independently of the camera roll and the shifted lens.
 * @param view Camera at pointer down.
 */
void LightMotion::CapturePlane(const Nerion::Detail::CameraViewport& view) {
    const auto  axes   = Nerion::Detail::CameraAxes(view.pose_);
    const auto& eye    = view.pose_.eye_;
    const auto  source = LightUnits::Source(lamp_);
    const auto& point  = source.target_;
    const auto  depth =
        glm::dot(axes[2], glm::vec3{point.x_ - eye.x_, point.y_ - eye.y_, point.z_ - eye.z_});
    const float scale = view.orthographic_ ? 1.f : std::max(depth, view.near_) / view.near_;
    const auto [left, right, bottom, top] = view.bounds_;
    right_                                = axes[0] * ((right - left) * scale / view.size_.x_);
    down_                                 = axes[1] * ((bottom - top) * scale / view.size_.y_);
}

/**
 * @brief Change only the look-at point. Reject the singular zero-length beam.
 * @param target New world-space point.
 * @return Retargeted light at the original position.
 */
Lamp LightMotion::Aim(std::array<float, 3> target) const {
    if (target == lamp_.target_ || lamp_.kind_ == Lamp::POINT) {
        return lamp_;
    }
    const auto  p      = LightUnits::Source(lamp_).position_;
    const float length = std::hypot(target[0] - p.x_, target[1] - p.y_, target[2] - p.z_);
    if (!(length >= .01f && length <= 1.e8f)) {
        return lamp_;
    }
    auto next    = lamp_;
    next.target_ = target;
    return LightUnits::Translated(next, p);
}

/**
 * @brief Map screen travel to emission, beam angle or emitter dimensions.
 * @param pointer Current effective point in the captured viewport.
 * @return A new light without changing unrelated fields.
 */
Lamp LightMotion::Evaluate(glm::vec2 pointer) const {
    using Kind       = Nerion::LightGrip::Kind;
    const auto delta = pointer - start_;
    if (glm::dot(delta, delta) < 1.e-6f) {
        return lamp_;
    }
    auto       result = lamp_;
    const auto scale  = grip_.Scale(delta);
    switch (grip_.kind_) {
    case Kind::POSITION: return lamp_;
    case Kind::AIM:      {
        const auto           source = LightUnits::Source(lamp_);
        const auto&          p      = source.target_;
        const auto           motion = delta.x * right_ + delta.y * down_;
        std::array<float, 3> world{p.x_ + motion.x, p.y_ + motion.y, p.z_ + motion.z};
        if (snap_) {
            world = SnapTravel({p.x_, p.y_, p.z_}, world);
        }
        return Aim(world);
    }
    case Kind::ENERGY:
        result.energy_ = int(std::clamp(std::round(lamp_.energy_ + delta.x), 0.f, 500.f));
        break;
    case Kind::CONE:
        if (grip_.proxy_) {
            // A very narrow beam must still be easy to open without hundreds of pixels of travel.
            result.angle_ = std::clamp(int(std::round(lamp_.angle_ + delta.x * .25f)), 1, 85);
            break;
        }
        result.angle_ = std::clamp(
            int(std::round(
                std::atan(scale * std::tan(lamp_.angle_ * LightUnits::kDegree)) /
                LightUnits::kDegree)),
            1,
            85);
        break;
    case Kind::WIDTH:
    case Kind::HEIGHT: {
        auto&      length = grip_.kind_ == Kind::WIDTH ? result.width_ : result.height_;
        const int  extent = std::clamp(int(lamp_.Reference() * 2.f), 800, 5000);
        const auto pixels = grip_.kind_ == Kind::WIDTH ? delta.x : -delta.y;
        const auto value  = grip_.proxy_
                                ? length + pixels * std::clamp(lamp_.Reference() / 240.f, .5f, 20.f)
                                : length * scale;
        length = int(std::round(std::clamp(value, 1.f, float(std::max(length, extent)))));
        break;
    }
    }
    return result;
}
}
