/**
 * @file model-orbit.cc
 * @brief Convert preview input to spherical camera movement and optical zoom.
 */

#include "model-orbit.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace XOS::Nerion::sample {

/**
 * @brief Derive the initial orbit from the fitted eye and target.
 * @param camera Live preview camera controlled by this orbit.
 */
ModelOrbit::ModelOrbit(PerspectiveCamera& camera) noexcept
    : camera_(camera),
      target_(camera.Target()),
      radius_(std::hypot(
          camera.position_.x_ - target_.x_, camera.position_.y_ - target_.y_,
          camera.position_.z_ - target_.z_)),
      azimuth_(std::atan2(camera.position_.x_ - target_.x_, camera.position_.z_ - target_.z_)),
      elevation_(std::atan2(
          camera.position_.y_ - target_.y_,
          std::hypot(camera.position_.x_ - target_.x_, camera.position_.z_ - target_.z_))),
      initial_zoom_(camera.Zoom()) {
}

/**
 * @brief Start measuring movement at the exact click location.
 * @param position Cursor coordinates in logical window pixels.
 */
void ModelOrbit::BeginDrag(const Vec2& position) noexcept {
    cursor_ = position;
}

/**
 * @brief Discard the last position so the next drag cannot inherit its delta.
 */
void ModelOrbit::EndDrag() noexcept {
    cursor_.reset();
}

/**
 * @brief Rotate the eye while keeping the model's pivot and orbit radius fixed.
 * @param position Latest logical cursor coordinates.
 * @return Whether the eye moved.
 */
bool ModelOrbit::Drag(const Vec2& position) noexcept {
    if (!cursor_ || radius_ <= 0 ||
        (position.x_ == cursor_->x_ && position.y_ == cursor_->y_)) {
        return false;
    }

    constexpr float kRadiansPerPixel = 0.008f;
    constexpr float kFullCircle = 2 * std::numbers::pi_v<float>;
    // Leave one degree at each pole to keep the look direction distinct from world up.
    constexpr float kMaxElevation = 89 * std::numbers::pi_v<float> / 180;
    const float azimuth = std::remainder(
        azimuth_ - (position.x_ - cursor_->x_) * kRadiansPerPixel, kFullCircle);
    const float elevation = std::clamp(
        elevation_ + (position.y_ - cursor_->y_) * kRadiansPerPixel,
        -kMaxElevation, kMaxElevation);
    cursor_ = position;
    if (azimuth == azimuth_ && elevation == elevation_) {
        return false;
    }

    azimuth_ = azimuth;
    elevation_ = elevation;
    const float horizontalRadius = radius_ * std::cos(elevation_);
    camera_.position_.Set(
        target_.x_ + horizontalRadius * std::sin(azimuth_),
        target_.y_ + radius_ * std::sin(elevation_),
        target_.z_ + horizontalRadius * std::cos(azimuth_));
    return true;
}

/**
 * @brief Use proportional optical zoom for both discrete wheels and trackpads.
 * @param steps Signed scroll delta from GLFW.
 * @return Whether the camera magnification changed.
 */
bool ModelOrbit::Zoom(double steps) {
    if (!std::isfinite(steps) || steps == 0) {
        return false;
    }

    constexpr double kLogZoomPerStep = 0.12;
    constexpr double kMinZoom = 0.35;
    constexpr double kMaxZoom = 4;
    // Clamp in log space so even a large trackpad event cannot overflow the exponential.
    const double logZoom =
        std::log(double(camera_.Zoom()) / initial_zoom_) + kLogZoomPerStep * steps;
    const auto zoom = static_cast<float>(initial_zoom_ * std::exp(
        std::clamp(logZoom, std::log(kMinZoom), std::log(kMaxZoom))));
    if (zoom == camera_.Zoom()) {
        return false;
    }
    camera_.SetZoom(zoom);
    return true;
}

}  // namespace XOS::Nerion::sample
