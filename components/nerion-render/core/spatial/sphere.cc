/**
 * @file sphere.cc
 * @brief Containment queries on spherical bounds.
 */

#include "sphere.h"

#include <cmath>

namespace XOS::Nerion {

/**
 * @brief Test whether the sphere radius describes a bound.
 * @return True when the radius is invalid or absent.
 */
bool Sphere::IsEmpty() const noexcept {
    return !(radius_ >= 0 && std::isfinite(radius_));
}

/**
 * @brief Test a coordinate against the sphere without reducing precision.
 * @param point Candidate point.
 * @return True when its distance from the center is at most the radius.
 */
bool Sphere::ContainsPoint(Vec3 point) const noexcept {
    return !IsEmpty() && std::hypot(
                             double(point.x_) - center_.x_,
                             double(point.y_) - center_.y_,
                             double(point.z_) - center_.z_) <= radius_;
}

}  // namespace XOS::Nerion
