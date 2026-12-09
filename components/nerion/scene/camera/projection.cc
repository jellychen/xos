/**
 * @file projection.cc
 * @brief Validates the clip range shared by all scene cameras.
 */

#include "projection.h"
#include "../object-3d.h"
#include "../object-transform.h"

#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace XOS::Nerion {

/**
 * @brief Validates the clip range for a concrete projection.
 * @param nearPlane Near clipping distance in scene units.
 * @param farPlane Far clipping distance in scene units.
 * @param orthographic Whether the clip range is for an orthographic projection.
 */
Camera::Camera(float nearPlane, float farPlane, bool orthographic)
    : near_plane_(nearPlane), far_plane_(farPlane), orthographic_(orthographic) {
    // An infinite far distance is well-defined for perspective only.
    const bool validNear =
        std::isfinite(nearPlane) && (orthographic ? nearPlane >= 0 : nearPlane > 0);
    if (!validNear || !(farPlane > nearPlane) || (orthographic && !std::isfinite(farPlane))) {
        throw std::invalid_argument("Invalid camera clip planes");
    }
}

/**
 * @brief Give finite-depth effects a reference far distance when geometric clipping is open.
 * @return Finite reference range for preview and effects that depend on normalized depth.
 */
float Camera::DepthEffectFarPlane() const noexcept {
    if (std::isfinite(far_plane_)) {
        return far_plane_;
    }
    // Match the reference loader's nominal range for ordinary asset units. Ensure a larger
    // authored near distance still yields an ordered, finite effect range.
    constexpr float kReferenceDistance = 2e6f;
    const double    far                = std::clamp(
        2.0 * near_plane_, double(kReferenceDistance), double(std::numeric_limits<float>::max()));
    return static_cast<float>(far);
}

/**
 * @brief Reference an optional live scene node without creating an ownership cycle.
 * @param node Scene node that supplies the eye's frame of reference.
 */
void Camera::SetMount(const std::shared_ptr<const Object3D>& node) noexcept {
    mount_ = node;
}

/**
 * @brief Resolve authored camera offsets, roll and the live mount transform.
 * @return World-space pose used to build the current View matrix.
 * @throws std::invalid_argument If the up vector is invalid or the mount has no usable basis.
 */
CameraPose Camera::Pose() const {
    return ResolvePose(
        {target_.x_ - position_.x_, target_.y_ - position_.y_, target_.z_ - position_.z_});
}

/**
 * @brief Resolve the eye and a supplied local direction without modifying the camera.
 * @param direction Forward vector relative to the camera's input coordinate space.
 * @return Eye, forward and up prepared for a world-space camera matrix.
 * @throws std::invalid_argument If the up vector or mount cannot establish a camera basis.
 */
CameraPose Camera::ResolvePose(Vec3 direction) const {
    // Preserve the established automatic up axis at the poles and honor an authored roll.
    constexpr float kVerticalThresholdSquared = 0.999f * 0.999f;
    glm::vec3       forward{direction.x_, direction.y_, direction.z_};
    glm::vec3       up{up_.x_, up_.y_, up_.z_};
    if (up == glm::vec3{0, 1, 0}) {
        // Keep the original pole test for default cameras and cube faces.
        if (!(forward.y * forward.y < kVerticalThresholdSquared * glm::dot(forward, forward))) {
            up = {0, 0, 1};
        }
    } else {
        const glm::dvec3 authored{up};
        const glm::dvec3 aim{forward};
        const auto upLengthSquared = glm::dot(authored, authored);
        if (!(upLengthSquared > 0) || !std::isfinite(upLengthSquared)) {
            throw std::invalid_argument("Camera up direction requires a finite nonzero vector");
        }
        const auto forwardLengthSquared = glm::dot(aim, aim);
        const auto alongUp = glm::dot(aim, authored);
        if (alongUp * alongUp < kVerticalThresholdSquared * forwardLengthSquared * upLengthSquared) {
            up = glm::vec3{authored / std::sqrt(upLengthSquared)};
        } else {
            // Pick an axis away from the direction the lens is aiming.
            up = aim.z * aim.z < 0.5 * forwardLengthSquared ? glm::vec3{0, 0, 1}
                                                          : glm::vec3{0, 1, 0};
        }
    }
    glm::vec4 eye{position_.x_, position_.y_, position_.z_, 1};
    if (const auto mount = mount_.lock()) {
        // Scale affects translation of nested offsets, while the lens uses a rigid basis.
        const auto world = Detail::WorldTransform(*mount);
        glm::mat3  axes{world};
        const auto x           = glm::length(axes[0]);
        const auto y           = glm::length(axes[1]);
        const auto z           = glm::length(axes[2]);
        const auto determinant = glm::determinant(axes);
        if (!(x > 0 && y > 0 && z > 0) || determinant == 0 || !std::isfinite(determinant)) {
            throw std::invalid_argument("Camera mount requires a finite, non-singular transform");
        }
        // Strip scale with the signed X convention used to decompose glTF matrix nodes.
        axes[0] /= std::copysign(x, determinant);
        axes[1] /= y;
        axes[2] /= z;
        const auto rotation = glm::normalize(glm::quat_cast(axes));
        eye                 = world * eye;
        forward             = rotation * forward;
        up                  = rotation * up;
    }
    return {
        {    eye.x,     eye.y,     eye.z},
        {forward.x, forward.y, forward.z},
        {     up.x,      up.y,      up.z}
    };
}

/**
 * @brief Apply a validated projection magnification.
 * @param zoom Positive finite multiplier relative to the authored view bounds.
 * @throws std::invalid_argument If the multiplier cannot define a usable zoom.
 */
void Camera::SetZoom(float zoom) {
    if (!(zoom > 0) || !std::isfinite(zoom)) {
        throw std::invalid_argument("Camera zoom must be finite and positive");
    }
    zoom_ = zoom;
}

/**
 * @brief Validate the full-image and tile sizes before replacing the active crop.
 * @param fullWidth Width of the complete image in pixels.
 * @param fullHeight Height of the complete image in pixels.
 * @param x Horizontal offset measured from the full image's left edge.
 * @param y Vertical offset measured from the full image's top edge.
 * @param width Tile width in pixels.
 * @param height Tile height in pixels.
 * @throws std::invalid_argument If a coordinate is nonfinite or a size is nonpositive.
 */
void Camera::SetViewOffset(
    double fullWidth, double fullHeight, double x, double y, double width, double height) {
    // An invalid update leaves the current projection untouched.
    if (!(fullWidth > 0 && fullHeight > 0 && width > 0 && height > 0) ||
        !std::isfinite(fullWidth) || !std::isfinite(fullHeight) || !std::isfinite(x) ||
        !std::isfinite(y) || !std::isfinite(width) || !std::isfinite(height)) {
        throw std::invalid_argument(
            "Camera view offset requires finite values and positive extents");
    }
    view_offset_ = Detail::CameraViewOffset{fullWidth, fullHeight, x, y, width, height};
}

/**
 * @brief Remove the crop so subsequent views use the complete frustum.
 */
void Camera::ClearViewOffset() noexcept {
    view_offset_.reset();
}

/**
 * @brief Convert full-image pixels to distances across the clip plane.
 * @param bounds Full bounds in left, right, bottom and top order.
 * @return Clipped or full bounds at the precision used by the projection matrix.
 */
std::array<float, 4> Camera::CropViewBounds(const std::array<double, 4>& bounds) const noexcept {
    auto [left, right, bottom, top] = bounds;
    if (view_offset_) {
        // Convert one full-image pixel to camera space along each axis.
        const auto& tile = *view_offset_;
        const auto  dx   = (right - left) / tile.full_width_;
        const auto  dy   = (top - bottom) / tile.full_height_;

        // Pixel Y grows down the image, while camera-space Y increases from bottom to top.
        left += tile.x_ * dx;
        right = left + tile.width_ * dx;
        top -= tile.y_ * dy;
        bottom = top - tile.height_ * dy;
    }
    return {float(left), float(right), float(bottom), float(top)};
}

}  // namespace XOS::Nerion
