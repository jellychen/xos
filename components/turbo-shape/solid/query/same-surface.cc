/**
 * @file same-surface.cc
 * @brief Tests analytic surface coincidence on a bounded region.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "face-surface.h"
#include "solid/affine/axes.h"
#include "solid/affine/orthogonal.h"
#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace XOS::TS::Solid {

namespace {
using Point = glm::dvec3;
using Kind  = FaceSurfaceKind;

/**
 * @brief Reconstructs the placement Z direction from its two stored orthogonal axes.
 * @param axis Input normal replaced with placement Z.
 * @return False for singular input.
 */
bool Placement(Point& axis) noexcept {
    Point y(0.), z;
    if (!Detail::OrthogonalFrame(axis, y, z)) {
        return false;
    }
    axis = glm::cross(y, z);
    return Detail::Unitize(axis);
}

/**
 * @brief Follows the six point-to-line tests of SmAxis2Placement::AreCoaxial.
 * @param a First placed axis.
 * @param b Second placed axis.
 * @param tol Absolute spatial tolerance.
 * @param reach Offset to the two stations on each axis.
 * @return True when all six projected distances pass.
 */
bool Stations(const RotationAxis& a, const RotationAxis& b, double tol, double reach) noexcept {
    const auto near = [&](const RotationAxis& line, Point p) {
        const auto& v = line.direction_;
        const auto  t = glm::dot(p - line.origin_, v) / glm::dot(v, v);
        return glm::distance(line.origin_ + t * v, p) <= tol;
    };
    return near(a, b.origin_) && near(b, a.origin_) && near(a, b.origin_ + reach * b.direction_) &&
           near(a, b.origin_ - reach * b.direction_) && near(b, a.origin_ + reach * a.direction_) &&
           near(b, a.origin_ - reach * a.direction_);
}

/**
 * @brief Converts the analytic label into a plane, signed radius law, sphere or torus.
 * @param s Label replaced by the comparison parameters.
 * @param tol Distance at which a torus loses its hole.
 * @return True when all required data are finite and usable.
 */
bool Prepare(FaceSurface& s, double tol) noexcept {
    if (!Detail::Finite(s.origin_)) {
        return false;
    }
    if (s.kind_ == Kind::SPHERE) {
        return std::isfinite(s.radius_);
    }
    const auto scale = std::max({std::abs(s.axis_.x), std::abs(s.axis_.y), std::abs(s.axis_.z)});
    if (!(scale > 0.) || !Detail::Finite(s.axis_)) {
        return false;
    }
    s.axis_ /= scale;
    if (!Detail::Unitize(s.axis_)) {
        return false;
    }
    if (s.kind_ == Kind::PLANE) {
        return true;
    }
    if (!Placement(s.axis_)) {
        return false;
    }
    switch (s.kind_) {
    case Kind::CYLINDER:
        s.kind_       = Kind::CONE;
        s.half_angle_ = 0.;
        return std::isfinite(s.radius_);
    case Kind::CONE:
        if (!(std::abs(s.half_angle_) < std::numbers::pi / 2.)) {
            return false;
        }
        s.radius_     = 0.;
        s.half_angle_ = std::tan(s.half_angle_);
        return true;
    case Kind::TORUS:
        if (!std::isfinite(s.minor_)) {
            return false;
        }
        if (std::abs(s.radius_) <= tol) {
            s.kind_   = Kind::SPHERE;
            s.radius_ = s.minor_;
        }
        return std::isfinite(s.radius_);
    default: return false;
    }
}

/**
 * @brief Tests the radius laws after shifting their origins toward the region centre.
 * @param a First linear radius law.
 * @param b Second linear radius law.
 * @param tol Spatial tolerance.
 * @param middle Box midpoint.
 * @param corners Box corners.
 * @param reach Box diagonal.
 * @return True for matching slopes and intercepts over the box in either sense.
 */
bool Cones(
    FaceSurface                 a,
    FaceSurface                 b,
    double                      tol,
    Point                       middle,
    const std::array<Point, 8>& corners,
    double                      reach) noexcept {
    for (auto* s : {&a, &b}) {
        const auto along = glm::dot(middle - s->origin_, s->axis_);
        s->origin_ += s->axis_ * along;
        s->radius_ += s->half_angle_ * along;
    }
    if (!Stations({a.origin_, a.axis_}, {b.origin_, b.axis_}, tol, reach)) {
        return false;
    }
    const auto radius = b.radius_ + b.half_angle_ * glm::dot(a.origin_ - b.origin_, b.axis_);
    const auto slope  = std::copysign(1., glm::dot(a.axis_, b.axis_)) * b.half_angle_;
    double     lo = std::numeric_limits<double>::infinity(), hi = -lo;
    for (auto p : corners) {
        const auto h = glm::dot(p - a.origin_, a.axis_);
        lo           = std::min(lo, h);
        hi           = std::max(hi, h);
    }
    const auto matches = [&](double r, double s) {
        for (auto h : {lo, hi}) {
            if (!(std::abs((a.radius_ + a.half_angle_ * h) - (r + s * h)) <= tol)) {
                return false;
            }
        }
        return true;
    };
    return matches(radius, slope) || matches(-radius, -slope);
}
}

/**
 * @brief Tests both origins and four offset stations against the opposite placement axis.
 * @param a First axis.
 * @param b Second axis.
 * @param tolerance Spatial tolerance.
 * @param reach Offset from each placement origin.
 * @return True if every distance is within tolerance.
 */
bool AreCoaxial(
    const RotationAxis& a,
    const RotationAxis& b,
    double              tolerance,
    double              reach) noexcept {
    if (!Detail::Finite(a.origin_) || !Detail::Finite(b.origin_) || !std::isfinite(tolerance) ||
        !std::isfinite(reach)) {
        return false;
    }
    auto x = UnitAxisDirection(a.direction_, 0.), y = UnitAxisDirection(b.direction_, 0.);
    if (!x || !y || !Placement(*x) || !Placement(*y)) {
        return false;
    }
    return Stations({a.origin_, *x}, {b.origin_, *y}, std::abs(tolerance), reach);
}

/**
 * @brief Compares the underlying analytic surfaces over a finite box.
 * @param a First support.
 * @param b Second support.
 * @param tolerance Nonnegative model distance.
 * @param low Lower box corner.
 * @param high Upper box corner.
 * @return True when both definitions agree within the requested region.
 */
bool SameSurface(
    const FaceSurface& a,
    const FaceSurface& b,
    double             tolerance,
    glm::dvec3         low,
    glm::dvec3         high) noexcept {
    const auto reach = glm::length(high - low);
    if (!(tolerance >= 0. && std::isfinite(tolerance) && std::isfinite(reach) && reach > 0.) ||
        glm::any(glm::greaterThan(low, high))) {
        return false;
    }
    auto x = a, y = b;
    if (!Prepare(x, tolerance) || !Prepare(y, tolerance) || x.kind_ != y.kind_) {
        return false;
    }
    if (a.kind_ == b.kind_ && a.origin_ == b.origin_ && a.axis_ == b.axis_ &&
        a.radius_ == b.radius_ && a.minor_ == b.minor_ && a.half_angle_ == b.half_angle_) {
        return true;
    }
    if (x.kind_ == Kind::SPHERE) {
        return glm::distance(x.origin_, y.origin_) <= tolerance &&
               std::abs(x.radius_ - y.radius_) <= tolerance;
    }
    std::array<Point, 8> corners;
    for (unsigned i = 0; i < 8; ++i) {
        corners[i] = {i & 1 ? high.x : low.x, i & 2 ? high.y : low.y, i & 4 ? high.z : low.z};
    }
    if (x.kind_ == Kind::CONE) {
        return Cones(x, y, tolerance, (high + low) / 2., corners, reach);
    }
    if (x.kind_ == Kind::TORUS) {
        double far = 0.;
        for (auto p : corners) {
            far = std::max({far, glm::distance(p, x.origin_), glm::distance(p, y.origin_)});
        }
        return Stations({x.origin_, x.axis_}, {y.origin_, y.axis_}, tolerance, far) &&
               glm::distance(x.origin_, y.origin_) <= tolerance &&
               std::abs(x.radius_ - y.radius_) <= tolerance &&
               std::abs(x.minor_ - y.minor_) <= tolerance;
    }
    constexpr double unit  = 27. * .5 * std::numeric_limits<double>::epsilon();
    const auto       angle = glm::dot(x.axis_, y.axis_);
    for (const auto p : corners) {
        const auto u = p - x.origin_, v = p - y.origin_;
        const auto h = glm::dot(u, x.axis_), k = glm::dot(v, y.axis_);
        const auto roundoff = unit / (1. - unit) * (glm::length(u) + glm::length(v));
        if (!(std::abs(h - k * angle) + roundoff <= tolerance &&
              std::abs(k - h * angle) + roundoff <= tolerance)) {
            return false;
        }
    }
    return true;
}

}
