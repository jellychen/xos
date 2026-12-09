/**
 * @file framing.cc
 * @brief Fit a scene subtree into the current camera projection.
 */

#include "projection.h"
#include "../object-transform.h"
#include "../scene-bounds.h"

#include <glm/gtc/matrix_inverse.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace XOS::Nerion {
namespace {

/**
 * @brief Convert a scene vector to double precision for bounds and placement calculations.
 * @param vector Cartesian vector stored in the public scene representation.
 * @return The same Cartesian coordinates in GLM order.
 */
glm::dvec3 ToDouble(Vec3 vector) noexcept {
    return {vector.x_, vector.y_, vector.z_};
}

/**
 * @brief Convert validated camera coordinates to their authored storage type.
 * @param vector Cartesian coordinates already checked against the float range.
 * @return Camera input coordinates.
 */
Vec3 ToScene(glm::dvec3 vector) noexcept {
    return {float(vector.x), float(vector.y), float(vector.z)};
}

/**
 * @brief Check that copying coordinates into the camera cannot overflow.
 * @param vector Proposed camera input or source bounds.
 * @return True when every coordinate is finite and fits in a float.
 */
bool FitsScene(glm::dvec3 vector) noexcept {
    constexpr double kLimit = std::numeric_limits<float>::max();
    return std::abs(vector.x) <= kLimit && std::abs(vector.y) <= kLimit &&
           std::abs(vector.z) <= kLimit;
}

}  // namespace

/**
 * @brief Solve the camera placement and range required by the active projection.
 * @param root Subtree whose visible base geometry defines the world-space box.
 * @param viewAspect Width divided by height of the destination View.
 * @param padding Multiplier of at least one around the projected box.
 * @return True when a complete, representable fit was committed to the camera.
 * @throws std::invalid_argument For invalid fit settings or an invalid camera basis.
 */
bool Camera::Frame(const Object3D& root, float viewAspect, float padding) {
    if (!(viewAspect > 0 && padding >= 1) || !std::isfinite(viewAspect) ||
        !std::isfinite(padding)) {
        throw std::invalid_argument(
            "Camera framing needs a positive aspect and padding of at least one");
    }
    const auto bounds = SceneBounds::From(root);
    if (!bounds) {
        // Loading an empty scene or a group of lights needs no camera update.
        return false;
    }
    const auto low  = ToDouble(bounds->minimum_);
    const auto high = ToDouble(bounds->maximum_);
    if (!FitsScene(low) || !FitsScene(high) || glm::any(glm::greaterThan(low, high))) {
        return false;
    }
    const auto half   = (high - low) * 0.5;
    const auto center = low + half;

    // Keep the existing orientation in its own coordinate space. A coincident eye and target
    // can still frame a model by starting along the customary camera axis.
    const auto localDelta   = ToDouble(target_) - ToDouble(position_);
    const auto localLength  = glm::length(localDelta);
    const auto localForward = localLength > 0 && std::isfinite(localLength)
                                  ? localDelta / localLength
                                  : glm::dvec3{0, 0, -1};
    const auto pose         = ResolvePose(ToScene(localForward));
    const auto forward      = glm::normalize(ToDouble(pose.forward_));
    const auto right        = glm::normalize(glm::cross(forward, ToDouble(pose.up_)));
    const auto up           = glm::cross(right, forward);

    // Support along an axis gives the exact extent of the centered box in that direction.
    const auto extent   = [&](const glm::dvec3& axis) { return glm::dot(glm::abs(axis), half); };
    const auto depth    = extent(forward);
    const auto radius   = glm::length(half);
    const auto scale    = radius > 0 ? radius : 1.0;
    double     distance = radius > 0 ? depth + radius * 0.05 : scale;

    auto         frustum = Bounds(viewAspect);
    const double width   = double(frustum[1]) - frustum[0];
    const double height  = double(frustum[3]) - frustum[2];
    if (!(width > 0 && height > 0) || !std::isfinite(width) || !std::isfinite(height)) {
        return false;
    }

    float zoom = zoom_;
    if (orthographic_) {
        // Preserve the lens dimensions and crop while scaling the fit to the tighter axis.
        const auto horizontal = extent(right) * (2.0 * padding);
        const auto vertical   = extent(up) * (2.0 * padding);
        if (horizontal > 0 || vertical > 0) {
            const auto x =
                horizontal > 0 ? width / horizontal : std::numeric_limits<double>::infinity();
            const auto y =
                vertical > 0 ? height / vertical : std::numeric_limits<double>::infinity();
            const auto fitted = zoom_ * std::min(x, y);
            if (!(fitted >= std::numeric_limits<float>::min() &&
                  fitted <= std::numeric_limits<float>::max())) {
                return false;
            }
            zoom = static_cast<float>(fitted);
            // Angle and crop may shift the center when assigning zoom. Re-evaluate before commit.
            const float previous = zoom_;
            zoom_                = zoom;
            frustum              = Bounds(viewAspect);
            zoom_                = previous;
        }
        distance += scale;
    } else {
        // Solve all four side planes in world space. The center slope also accounts for
        // asymmetric film shift and tiled projections.
        const auto horizontal =
            (right * (2.0 * near_plane_) - forward * (double(frustum[0]) + frustum[1])) *
            (padding / width);
        const auto vertical =
            (up * (2.0 * near_plane_) - forward * (double(frustum[2]) + frustum[3])) *
            (padding / height);
        distance = std::max(
            {distance,
             extent(horizontal - forward),
             extent(horizontal + forward),
             extent(vertical - forward),
             extent(vertical + forward)});
    }

    const auto slope = orthographic_ ? 1.0 : distance / near_plane_;
    const auto shift =
        (right * (double(frustum[0]) + frustum[1]) + up * (double(frustum[2]) + frustum[3])) *
        (0.5 * slope);
    auto eye = center - forward * distance - shift;
    if (const auto mount = Mount()) {
        // Only the eye needs the inverse affine transform. ResolvePose applies mount rotation
        // to the local viewing axis separately, including for nonuniformly scaled mounts.
        const auto inverse = glm::inverse(glm::dmat4{Detail::WorldTransform(*mount)});
        eye                = glm::dvec3{
            inverse * glm::dvec4{eye, 1}
        };
    }
    const auto target  = eye + localForward * distance;
    const auto nearFit = (distance - depth) * 0.5;
    const auto farFit  = distance + depth + scale;
    if (!FitsScene(eye) || !FitsScene(target) ||
        !(nearFit >= std::numeric_limits<float>::min() &&
          farFit <= std::numeric_limits<float>::max())) {
        return false;
    }
    const auto newEye    = ToScene(eye);
    const auto newTarget = ToScene(target);
    if (newEye.x_ == newTarget.x_ && newEye.y_ == newTarget.y_ && newEye.z_ == newTarget.z_) {
        // At very large translations a small camera move may disappear at scene precision.
        return false;
    }

    // Verify the final lens at storage precision. Extremely small or off-center crops can
    // collapse after narrowing the new edges to float, even when the geometric fit is finite.
    const auto previousNear = near_plane_;
    const auto previousZoom = zoom_;
    near_plane_             = static_cast<float>(nearFit);
    zoom_                   = zoom;
    const auto final        = Bounds(viewAspect);
    near_plane_             = previousNear;
    zoom_                   = previousZoom;
    if (!(final[0] < final[1] && final[2] < final[3]) ||
        !std::ranges::all_of(final, [](float edge) { return std::isfinite(edge); })) {
        return false;
    }

    position_   = newEye;
    target_     = newTarget;
    near_plane_ = static_cast<float>(nearFit);
    far_plane_  = static_cast<float>(farFit);
    zoom_       = zoom;
    return true;
}

/**
 * @brief Skip an unavailable View or use its exact framebuffer aspect for framing.
 * @param root Subtree whose world-space bounds should fit in the image.
 * @param pixels Physical dimensions of the intended View.
 * @param padding Multiplier of at least one around the projected box.
 * @return True when the camera received a valid fit.
 */
bool Camera::Frame(const Object3D& root, PixelSize pixels, float padding) {
    if (pixels.width_ <= 0 || pixels.height_ <= 0) {
        return false;
    }
    return Frame(root, float(pixels.width_) / float(pixels.height_), padding);
}

}  // namespace XOS::Nerion
