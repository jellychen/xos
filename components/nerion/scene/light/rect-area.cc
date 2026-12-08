/**
 * @file rect-area.cc
 * @brief Defines the orientation and photometric controls of a rectangular light.
 */

#include "rect-area.h"

#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cmath>
#include <numbers>
#include <stdexcept>

namespace XOS::Nerion {

/**
 * @brief Initialize the emitter's color, luminance and geometric extents.
 * @param tint Linear RGB light tint.
 * @param intensity Luminance in candela per square meter.
 * @param width Full extent along the local X axis.
 * @param height Full extent along the local Y axis.
 */
RectAreaLight::RectAreaLight(Color tint, float intensity, float width, float height) noexcept
    : color_(tint), intensity_(intensity), width_(width), height_(height) {
}

/**
 * @brief Update the local quaternion so that the emitting side faces the target.
 * @param x Target X in the parent's coordinate system.
 * @param y Target Y in the parent's coordinate system.
 * @param z Target Z in the parent's coordinate system.
 */
void RectAreaLight::LookAt(float x, float y, float z) noexcept {
    const glm::vec3 towardTarget{x - position_.x_, y - position_.y_, z - position_.z_};
    const float     squaredLength = glm::dot(towardTarget, towardTarget);
    if (!(squaredLength > 0) || !std::isfinite(squaredLength)) {
        return;
    }
    const auto direction = towardTarget / std::sqrt(squaredLength);
    // Supply a stable up axis for lights aimed directly above or below their position.
    const auto up = std::abs(direction.y) > 0.99999f ? glm::vec3{0, 0, 1} : glm::vec3{0, 1, 0};
    const auto orientation = glm::quatLookAtRH(direction, up);
    quaternion_            = std::array{orientation.x, orientation.y, orientation.z, orientation.w};
}

/**
 * @brief Integrate the rectangle's constant luminance over its front hemisphere.
 * @return Emitted luminous flux in lumens.
 */
float RectAreaLight::Power() const noexcept {
    return intensity_ * (std::numbers::pi_v<float> * width_ * height_);
}

/**
 * @brief Convert luminous flux to luminance with the current emitting area.
 * @param lumens Requested emitted luminous flux.
 * @throws std::invalid_argument If a valid intensity cannot be derived.
 */
void RectAreaLight::SetPower(float lumens) {
    const float projectedArea = std::numbers::pi_v<float> * width_ * height_;
    if (!(width_ > 0 && height_ > 0 && projectedArea > 0 && lumens >= 0) ||
        !std::isfinite(projectedArea) || !std::isfinite(lumens)) {
        throw std::invalid_argument("Rectangular light power requires a finite positive area");
    }
    const float intensity = lumens / projectedArea;
    if (!std::isfinite(intensity)) {
        throw std::invalid_argument("Rectangular light luminance exceeds the supported range");
    }
    intensity_ = intensity;
}

}  // namespace XOS::Nerion
