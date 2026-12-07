/**
 * @file reflected.cc
 * @brief Compute mirrored views and oblique zero-to-one near clipping.
 */

#include "reflected.h"

#include <glm/geometric.hpp>
#include <glm/matrix.hpp>

#include <cmath>
#include <limits>

namespace XOS::Nerion::Detail {

/**
 * @brief Mirror the eye, aim and up vector in the specified world-space plane.
 * @param source Original camera and layer mask.
 * @param aspect Main View's aspect ratio.
 * @param up Source view basis up vector, including its fallback near vertical.
 * @param point A world-space point along the mirror plane.
 * @param normal World-space unit normal toward the original camera.
 * @param clipBias Clip-space bias in the reference's negative-one-to-one convention.
 */
ReflectedCamera::ReflectedCamera(
    const Camera& source,
    float         aspect,
    glm::vec3     up,
    glm::vec3     point,
    glm::vec3     normal,
    float         clipBias)
    : Camera(source.NearPlane(), source.FarPlane(), source.IsOrthographic()),
      bounds_(source.Bounds(aspect)),
      up_(glm::reflect(up, normal)),
      plane_(normal, -glm::dot(normal, point)),
      clip_bias_(clipBias * 0.5f) {
    const auto pose = source.Pose();
    const auto eye  = pose.eye_;
    const auto aim  = pose.forward_;
    const auto reflectedEye =
        point + glm::reflect(glm::vec3{eye.x_, eye.y_, eye.z_} - point, normal);
    const auto reflectedAim =
        reflectedEye + glm::reflect(glm::vec3{aim.x_, aim.y_, aim.z_}, normal);
    position_.Set(reflectedEye.x, reflectedEye.y, reflectedEye.z);
    LookAt(reflectedAim.x, reflectedAim.y, reflectedAim.z);
    layers_ = source.layers_;
    SetZoom(source.Zoom());
    // A right-handed mirrored camera flips the screen's horizontal basis.
    const float left = bounds_[0];
    bounds_[0]       = -bounds_[1];
    bounds_[1]       = -left;
}

/**
 * @brief Return the already zoom-adjusted bounds mirrored around the optical axis.
 * @param aspect Unused because construction accepts the source View's aspect.
 * @return Previously recorded horizontal and vertical frustum bounds.
 */
std::array<float, 4> ReflectedCamera::Bounds([[maybe_unused]] float aspect) const noexcept {
    return bounds_;
}

/**
 * @brief Map the world plane to depth zero and keep the opposite far corner at depth one.
 * @param projection Base zero-to-one camera projection.
 * @param view Reflected world-to-camera transform.
 * @return Oblique projection retaining the base XY and homogeneous coordinates.
 */
Matrix ReflectedCamera::ClipProjection(const Matrix& projection, const Matrix& view) const {
    const auto plane = glm::transpose(glm::inverse(view)) * plane_;
    // Select the far corner on the positive side of the view-space clip plane.
    const auto opposite =
        glm::inverse(projection) *
        glm::vec4{std::copysign(1.0f, plane.x), std::copysign(1.0f, plane.y), 1, 1};
    const float divisor = glm::dot(plane, opposite);
    if (!(divisor > std::numeric_limits<float>::epsilon())) {
        // The plane is beyond this frustum. Reject geometry instead of sampling a stale image.
        auto empty = projection;
        for (glm::length_t column = 0; column < 4; ++column) {
            empty[column][2] = -empty[column][3];
        }
        return empty;
    }
    const auto row    = plane / divisor;
    auto       result = projection;
    for (glm::length_t column = 0; column < 4; ++column) {
        result[column][2] = row[column];
    }
    result[2][2] -= clip_bias_;
    return result;
}

}  // namespace XOS::Nerion::Detail
