/**
 * @file ray.cc
 * @brief Half-line projection and analytic tests against boxes, spheres and planes.
 */

#include "ray.h"

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace XOS::Nerion {
namespace {

/**
 * @brief Convert public coordinates without losing float components.
 * @param point Renderer XYZ value.
 * @return Double-precision vector.
 */
[[nodiscard]] glm::dvec3 Convert(Vec3 point) noexcept {
    return {point.x_, point.y_, point.z_};
}

/**
 * @brief Test whether a vector can define a finite query.
 * @param point Candidate origin or direction.
 * @return True for three finite components.
 */
[[nodiscard]] bool Finite(Vec3 point) noexcept {
    return std::isfinite(point.x_) && std::isfinite(point.y_) && std::isfinite(point.z_);
}

}  // namespace

/**
 * @brief Validate and replace the ray.
 * @param origin Finite origin.
 * @param direction Finite nonzero direction to normalize.
 */
void Ray::Set(Vec3 origin, Vec3 direction) {
    const auto d      = Convert(direction);
    const auto length = glm::length(d);
    if (!Finite(origin) || !Finite(direction) || !(length > 0)) {
        throw std::invalid_argument("Ray requires a finite origin and nonzero direction");
    }
    origin_ = origin;
    direction_.Set(float(d.x / length), float(d.y / length), float(d.z / length));
}

/**
 * @brief Evaluate the ray in double precision before returning a public coordinate.
 * @param distance Parameter in scene units.
 * @return Position corresponding to the distance from the ray origin.
 */
Vec3 Ray::At(double distance) const noexcept {
    const auto p = Convert(origin_) + distance * glm::normalize(Convert(direction_));
    return {float(p.x), float(p.y), float(p.z)};
}

/**
 * @brief Clamp the projected distance to the positive half-line.
 * @param point Point to project.
 * @return Closest point along the ray.
 */
Vec3 Ray::ClosestPointToPoint(Vec3 point) const noexcept {
    return At(std::max(
        0.0, glm::dot(Convert(point) - Convert(origin_), glm::normalize(Convert(direction_)))));
}

/**
 * @brief Evaluate the closest-point norm in double precision.
 * @param point Query coordinate.
 * @return Euclidean distance from the ray.
 */
double Ray::DistanceToPoint(Vec3 point) const noexcept {
    const auto offset    = Convert(point) - Convert(origin_);
    const auto direction = glm::normalize(Convert(direction_));
    return glm::length(offset - std::max(0.0, glm::dot(offset, direction)) * direction);
}

/**
 * @brief Intersect the ray against all three box slabs.
 * @param box Inclusive spatial bounds.
 * @return Nearest positive intersection or no crossing.
 */
std::optional<Vec3> Ray::IntersectBox(const Box3& box) const noexcept {
    if (box.IsEmpty()) {
        return std::nullopt;
    }
    const auto low       = Convert(box.Minimum());
    const auto high      = Convert(box.Maximum());
    const auto origin    = Convert(origin_);
    const auto direction = glm::normalize(Convert(direction_));
    auto       first     = -std::numeric_limits<double>::infinity();
    auto       last      = std::numeric_limits<double>::infinity();
    for (unsigned axis = 0; axis < 3; ++axis) {
        if (direction[axis] == 0) {
            if (origin[axis] < low[axis] || origin[axis] > high[axis]) {
                return std::nullopt;
            }
            continue;
        }
        const auto a = (low[axis] - origin[axis]) / direction[axis];
        const auto b = (high[axis] - origin[axis]) / direction[axis];
        first        = std::max(first, std::min(a, b));
        last         = std::min(last, std::max(a, b));
        if (first > last || last < 0) {
            return std::nullopt;
        }
    }
    const auto parameter = first >= 0 ? first : last;
    return std::isfinite(parameter) ? std::optional{At(parameter)} : std::nullopt;
}

/**
 * @brief Solve the ray's first intersection with a spherical surface.
 * @param sphere Sphere bound with its authored radius.
 * @return Closest crossing in the ray's positive direction.
 */
std::optional<Vec3> Ray::IntersectSphere(const Sphere& sphere) const noexcept {
    if (sphere.IsEmpty() || !Finite(sphere.center_)) {
        return std::nullopt;
    }
    const auto offset         = Convert(sphere.center_) - Convert(origin_);
    const auto direction      = glm::normalize(Convert(direction_));
    const auto projected      = glm::dot(offset, direction);
    const auto normalDistance = glm::length(offset - projected * direction);
    if (normalDistance > sphere.radius_) {
        return std::nullopt;
    }
    const auto radius = sphere.radius_;
    const auto delta =
        radius == 0 ? 0.0
                    : radius * std::sqrt(std::max(0.0, 1.0 - std::pow(normalDistance / radius, 2)));
    const auto entry     = projected - delta;
    const auto exit      = projected + delta;
    const auto parameter = entry >= 0 ? entry : exit;
    return parameter >= 0 && std::isfinite(parameter) ? std::optional{At(parameter)} : std::nullopt;
}

/**
 * @brief Intersect a normalized plane equation with the half-line.
 * @param plane Infinite plane to test.
 * @return Crossing or empty when no forward point meets the plane.
 */
std::optional<Vec3> Ray::IntersectPlane(const Plane& plane) const noexcept {
    const auto along  = glm::dot(Convert(plane.Normal()), glm::normalize(Convert(direction_)));
    const auto offset = plane.DistanceToPoint(origin_);
    if (along == 0) {
        return offset == 0 ? std::optional{origin_} : std::nullopt;
    }
    const auto distance = -offset / along;
    return distance >= 0 && std::isfinite(distance) ? std::optional{At(distance)} : std::nullopt;
}

}  // namespace XOS::Nerion
