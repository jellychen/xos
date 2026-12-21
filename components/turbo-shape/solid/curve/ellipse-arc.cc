/**
 * @file ellipse-arc.cc
 * @brief Recovers directed ellipse geometry and maps native spline parameters to angles.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "ellipse-arc.h"

#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {
/**
 * @brief Tests a planar displacement after ellipse extraction.
 * @param v Candidate coordinate.
 * @return True for finite components.
 */
bool FinitePair(glm::dvec2 v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y);
}
}

/**
 * @brief Recognizes an elliptic rational quadratic with unit endpoint weights.
 * @param a Start point.
 * @param apex Middle control.
 * @param b End point.
 * @param weight Positive middle weight strictly below one.
 * @return Oriented ellipse arc or no result for a singular or nonelliptic control net.
 */
std::optional<EllipseArc>
ConicEllipseArc(glm::dvec2 a, glm::dvec2 apex, glm::dvec2 b, double weight) noexcept {
    if (!(weight > 1.e-9 && weight < 1. - 1.e-6)) {
        return {};
    }
    const auto left = a - apex, right = b - apex, mid = (left + right) * .5;
    const auto offset = mid + mid * (weight * weight / (1. - weight * weight));
    const auto center = apex + offset;
    const auto alpha  = std::acos(weight);
    const auto u = (mid - offset) / weight, v = (right - mid) / std::sin(alpha);
    const auto determinant = u.x * v.y - u.y * v.x;
    if (!FinitePair(center) || !std::isfinite(determinant) || std::abs(determinant) < 1.e-18) {
        return {};
    }

    const double cross = 2. * glm::dot(u, v), difference = glm::dot(u, u) - glm::dot(v, v);
    if (!std::isfinite(cross) || !std::isfinite(difference)) {
        return {};
    }
    const auto rotation = .5 * std::atan2(cross, difference);
    const auto major    = u * std::cos(rotation) + v * std::sin(rotation),
               minor    = v * std::cos(rotation) - u * std::sin(rotation);
    const auto size     = std::hypot(major.x, major.y);
    if (!(size > 1.e-12)) {
        return {};
    }
    const auto ratio = std::hypot(minor.x, minor.y) / size;
    if (!(ratio > 0. && ratio <= 1.)) {
        return {};
    }
    const auto sign = determinant > 0. ? 1. : -1.;
    return EllipseArc{center, major, ratio, sign * (-alpha - rotation), sign * (alpha - rotation)};
}

/**
 * @brief Converts a native spline trim to increasing angle bounds of its ellipse label.
 * @param native Spline parameterization of the ellipse.
 * @param interval Native ordered parameter range.
 * @param frame Orthonormal frame of the ellipse.
 * @param radii Positive radii along the frame axes.
 * @return Unwrapped radian interval, one turn for coincident ends, or no value on failure.
 */
std::optional<glm::dvec2> EllipseInterval(
    const Curve&     native,
    glm::dvec2       interval,
    const PlaneForm& frame,
    glm::dvec2       radii) noexcept {
    const auto domain = native.Space().Range();
    if (!(domain.x <= interval.x && interval.x <= interval.y && interval.y <= domain.y &&
          radii.x > 0. && radii.y > 0. && FinitePair(radii))) {
        return {};
    }
    constexpr double kTurn = 2. * std::numbers::pi;
    glm::dvec2       angles{};
    for (int i = 0; i < 2; ++i) {
        const auto p = native.Point(interval[i]);
        if (!p) {
            return {};
        }
        const auto       v = *p - frame.origin_;
        const glm::dvec2 q(glm::dot(v, frame.du_) / radii.x, glm::dot(v, frame.dv_) / radii.y);
        if (!FinitePair(q) || !(std::abs(glm::length(q) - 1.) <= 1.e-8) ||
            !(std::abs(glm::dot(v, glm::cross(frame.du_, frame.dv_))) <= 1.e-5)) {
            return {};
        }
        const auto angle = std::atan2(q.y, q.x);
        angles[i]        = angle < 0. ? angle + kTurn : angle;
    }
    if (angles.y < angles.x) {
        angles.y += kTurn;
    }
    if (angles.y - angles.x <= 1.e-12) {
        angles.y = angles.x + kTurn;
    }
    return angles;
}

}
