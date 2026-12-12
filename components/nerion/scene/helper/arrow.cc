/**
 * @file arrow.cc
 * @brief Construct directional markers from standard line and triangle nodes.
 */

#include "arrow.h"
#include "plane.h"
#include "segments.h"
#include "../primitive/cone.h"
#include "../primitive/plane.h"

#include <glm/gtc/quaternion.hpp>
#include <cmath>
#include <stdexcept>

namespace XOS::Nerion {
namespace {

/**
 * @brief Map a unit model axis to the supplied direction, including opposite vectors.
 * @param axis Canonical local unit vector.
 * @param direction Nonzero direction in the parent's coordinate system.
 * @return Unit quaternion in Object3D's xyzw order.
 * @throws std::invalid_argument If the direction is zero or nonfinite.
 */
std::array<float, 4> Aim(glm::vec3 axis, Vec3 direction) {
    const glm::dvec3 vector = Detail::HelperVector(direction);
    const double     length = glm::length(vector);
    if (!(length > 0) || !std::isfinite(length)) {
        throw std::invalid_argument("Helper requires a finite nonzero direction");
    }
    const glm::quat q{axis, glm::vec3{vector / length}};
    return {q.x, q.y, q.z, q.w};
}

}  // namespace

/**
 * @brief Attach a shaft and a cone sharing one local direction.
 * @param direction Forward vector.
 * @param origin Starting point.
 * @param length Overall extent.
 * @param color Linear tint.
 * @param headLength Optional tip length.
 * @param headWidth Optional base diameter.
 */
ArrowHelper::ArrowHelper(
    Vec3                 direction,
    Vec3                 origin,
    float                length,
    Color                color,
    std::optional<float> headLength,
    std::optional<float> headWidth) {
    Detail::Segments shaft;
    shaft.Add({}, {0, 1, 0});
    shaft_    = CreateChild<Line>(shaft.Build(), Detail::HelperMaterial());
    head_     = CreateChild<Mesh>(std::make_shared<ConeGeometry>(0.5f, 1, 5), MeshBasicMaterial{});
    position_ = origin;
    SetDirection(direction);
    SetLength(length, headLength, headWidth);
    SetColor(color);
}

/**
 * @brief Rotate the children together about the arrow base.
 * @param direction New orientation in parent space.
 */
void ArrowHelper::SetDirection(Vec3 direction) {
    quaternion_ = Aim({0, 1, 0}, direction);
}

/**
 * @brief Keep the tip exactly at the requested distance from the origin.
 * @param length Overall length.
 * @param headLength Optional length of the front cone.
 * @param headWidth Optional cone diameter.
 */
void ArrowHelper::SetLength(
    float                length,
    std::optional<float> headLength,
    std::optional<float> headWidth) {
    Detail::HelperExtent(length);
    const float height = Detail::HelperExtent(headLength.value_or(0.2f * length));
    const float width  = Detail::HelperExtent(headWidth.value_or(0.2f * height));
    if (height > length) {
        throw std::invalid_argument("Arrow tip exceeds total length");
    }
    /*
     * A full-length cone needs no shaft. Keep a nonsingular hidden transform.
     */
    shaft_->visible_  = length > height;
    shaft_->scale_.y_ = shaft_->visible_ ? length - height : 1;
    head_->scale_.Set(width, height, width);
    head_->position_.y_ = length - 0.5f * height;
}

/**
 * @brief Publish a matching unlit tint for shaft and cone.
 * @param color Linear tint.
 */
void ArrowHelper::SetColor(Color color) {
    shaft_->material_.color_ = color;
    head_->SetMaterial(MeshBasicMaterial{.color_ = color});
}

/**
 * @brief Draw both diagonals and the perimeter over a translucent, double-sided face.
 * @param plane Local equation.
 * @param size Positive square side.
 * @param color Linear tint.
 */
PlaneHelper::PlaneHelper(const Plane& plane, float size, Color color)
    : Line(Detail::Segments{}.Build(), Detail::HelperMaterial()) {
    const float     half = Detail::HelperExtent(size) * 0.5f;
    const glm::vec3 corners[]{
        { half,  half, 0},
        {-half,  half, 0},
        {-half, -half, 0},
        { half, -half, 0}
    };
    Detail::Segments edges;
    for (unsigned i = 0; i < 4; ++i) {
        edges.Add(corners[i], corners[(i + 1) % 4]);
    }
    edges.Add(corners[0], corners[2]);
    edges.Add(corners[1], corners[3]);
    SetGeometry(edges.Build());
    material_.color_ = color;
    MeshBasicMaterial face{.color_ = color, .opacity_ = 0.2f};
    face.side_                 = MaterialSide::DOUBLE;
    face.depth_write_override_ = false;
    CreateChild<Mesh>(std::make_shared<PlaneGeometry>(size, size), face);
    Update(plane);
}

/**
 * @brief Resolve the closest coplanar point and rotate local Z onto the normal.
 * @param plane Normalized equation.
 */
void PlaneHelper::Update(const Plane& plane) {
    const auto      point = -plane.Constant() * glm::dvec3{Detail::HelperVector(plane.Normal())};
    const glm::vec3 center{point};
    if (!std::isfinite(glm::length(glm::dvec3{center}))) {
        throw std::invalid_argument("Plane helper exceeds scene coordinate range");
    }
    quaternion_ = Aim({0, 0, 1}, plane.Normal());
    position_.Set(center.x, center.y, center.z);
}

}  // namespace XOS::Nerion
