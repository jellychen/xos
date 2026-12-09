/**
 * @file plane.cc
 * @brief Normalization and distance computations for an infinite plane.
 */

#include "plane.h"

#include <cmath>
#include <stdexcept>

namespace XOS::Nerion {

/**
 * @brief Normalize the equation before any distance tests.
 * @param normal Finite nonzero direction.
 * @param constant Signed offset in the input equation.
 */
Plane::Plane(Vec3 normal, double constant) {
    const auto length = std::hypot(double(normal.x_), double(normal.y_), double(normal.z_));
    if (!(length > 0) || !std::isfinite(length) || !std::isfinite(constant / length)) {
        throw std::invalid_argument("Plane requires a finite, nonzero normal and finite offset");
    }
    normal_.Set(float(normal.x_ / length), float(normal.y_ / length), float(normal.z_ / length));
    constant_ = constant / length;
}

/**
 * @brief Create an equation constrained to a supplied point.
 * @param normal Finite nonzero direction.
 * @param point Coordinate that lies on the new plane.
 */
void Plane::SetFromNormalAndCoplanarPoint(Vec3 normal, Vec3 point) {
    const auto offset = -(double(normal.x_) * point.x_ + double(normal.y_) * point.y_ +
                          double(normal.z_) * point.z_);
    *this = Plane{normal, offset};
}

/**
 * @brief Compute signed distance using the normalized coefficients.
 * @param point Coordinate in the plane's own space.
 * @return Signed distance toward the normal.
 */
double Plane::DistanceToPoint(Vec3 point) const noexcept {
    return double(normal_.x_) * point.x_ + double(normal_.y_) * point.y_ +
           double(normal_.z_) * point.z_ + constant_;
}

}  // namespace XOS::Nerion
