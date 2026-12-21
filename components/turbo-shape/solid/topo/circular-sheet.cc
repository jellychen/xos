/**
 * @file circular-sheet.cc
 * @brief Evaluates exact circular boundaries independently of display tessellation.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "circular-sheet.h"

#include <cmath>
#include <limits>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Rejects degenerate, unresolved or nonfinite circles and tilted parameter frames.
 * @return True for a resolvable oriented disk or annulus.
 */
CircularSheet::operator bool() const noexcept {
    const auto&  x      = plane_.du_;
    const auto&  y      = plane_.dv_;
    const double extent = glm::length(plane_.origin_) + radius_;
    const double limit  = 64. * std::numeric_limits<double>::epsilon() * extent;
    const double area   = std::numbers::pi * (radius_ - inner_radius_) * (radius_ + inner_radius_);
    return std::abs(glm::dot(x, x) - 1.) < 1e-12 && std::abs(glm::dot(y, y) - 1.) < 1e-12 &&
           std::abs(glm::dot(x, y)) < 1e-12 && std::isfinite(extent) && radius_ > 0. &&
           radius_ - inner_radius_ > limit && std::isfinite(inner_angle_) &&
           ((inner_radius_ == 0. && inner_angle_ == 0.) || inner_radius_ > limit) && area > 0. &&
           std::isfinite(area);
}

/**
 * @brief Uses the product of width and diameter to avoid cancellation on thin annuli.
 * @return Exact area in square model units, zero for an unusable sheet.
 */
double CircularSheet::Area() const noexcept {
    return *this ? std::numbers::pi * (radius_ - inner_radius_) * (radius_ + inner_radius_) : 0.;
}

/**
 * @brief Constructs a full-turn NURBS edge with face material on its left.
 * @param inner Select the hole loop.
 * @return Rational trim or no curve if the loop does not exist.
 */
std::optional<Curve> CircularSheet::Rim(bool inner) const {
    if (!*this || (inner && !inner_radius_)) {
        return {};
    }
    const auto& x = plane_.du_;
    const auto& y = plane_.dv_;
    const auto  radial =
        inner ? inner_radius_ * (std::cos(inner_angle_) * x + std::sin(inner_angle_) * y)
               : radius_ * x;
    return Curve::Arc(
        plane_.origin_, radial, glm::cross(x, y), (inner ? -2. : 2.) * std::numbers::pi);
}

}
