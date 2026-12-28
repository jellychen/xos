/**
 * @file contact-cylinder.cc
 * @brief Certifies interior separation at end planes, cylinder walls and bore rims.
 * @details Specializes SolidCore query/contact.rs for complete circular trims. See solid/NOTICE.
 */

#include "contact-support.h"
#include "solid/topo/round-profile.h"

#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace XOS::TS::Solid::Detail::Contact {
namespace {

/**
 * @brief Directed upper bound on a binary64 sum, retaining exactly representable tangencies.
 * @param a First coordinate or distance.
 * @param b Signed displacement.
 * @return Sum rounded toward positive infinity, or infinity for overflow.
 */
double UpperSum(double a, double b) noexcept {
    const double sum = a + b;
    if (!std::isfinite(sum)) {
        return std::numeric_limits<double>::infinity();
    }
    const double part     = sum - a;
    const double residual = (a - (sum - part)) + (b - part);
    return residual > 0. ? std::nextafter(sum, std::numeric_limits<double>::infinity()) : sum;
}

/**
 * @brief Rounds a squared distance term outward for a circular trim certificate.
 * @param x Nonnegative magnitude.
 * @param upper True for the upper endpoint.
 * @return Conservative square, including exactly representable products.
 */
double Square(double x, bool upper) noexcept {
    const double value = x * x;
    /*
     * Below this bound the exact FMA residual can round to zero.
     */
    if (!std::isfinite(value) || value < std::numeric_limits<double>::min() * 0x1p54) {
        if (x == 0.) {
            return 0.;
        }
        return upper ? std::numeric_limits<double>::infinity() : 0.;
    }
    const double error = std::fma(x, x, -value);
    if (upper && error > 0.) {
        return std::nextafter(value, std::numeric_limits<double>::infinity());
    }
    return !upper && error < 0. ? std::nextafter(value, 0.) : value;
}

/**
 * @brief Encloses the radial distance of a point in the common cross section.
 * @param dx Directed first radial coordinate magnitude.
 * @param dy Directed second radial coordinate magnitude.
 * @param radius Nonnegative separating radius.
 * @param inside True to prove enclosure, false to prove exclusion.
 * @return True only for a certified non-strict radial inequality.
 */
bool Radial(double dx, double dy, double radius, bool inside) noexcept {
    if (!(radius >= 0. && std::isfinite(radius) && std::isfinite(dx) && std::isfinite(dy))) {
        return false;
    }
    const double x = Square(dx, inside), y = Square(dy, inside);
    const double r = Square(radius, !inside);
    if (inside) {
        return std::isfinite(r) && UpperSum(x, y) <= r;
    }
    return -UpperSum(-x, -y) >= r;
}

/**
 * @brief Identifies a complete cylinder or sleeve with an exact coordinate axis.
 * @param body Checked solid retaining the supports.
 * @return Axial dimension and borrowed round profile, or no supported cylinder.
 */
std::optional<std::pair<int, RoundProfile>> Cylinder(const Body& body) noexcept {
    const auto profile = ReadCompleteRoundProfile(body);
    if (!profile || profile->outer_->radius_ != profile->outer_->end_radius_) {
        return {};
    }
    const auto axis = glm::abs(profile->outer_->z_);
    for (int i = 0; i < 3; ++i) {
        Point direction{};
        direction[i] = 1.;
        if (axis == direction) {
            return std::pair{i, *profile};
        }
    }
    return {};
}

/**
 * @brief Tests the two end planes using the complete axial extent.
 * @param wall Outer cylinder support.
 * @param axis Common axial coordinate.
 * @return Enclosing interval in world coordinates.
 */
glm::dvec2 Slab(const AxialForm& wall, int axis) noexcept {
    const double start = wall.origin_[axis];
    return wall.z_[axis] > 0. ? glm::dvec2(start, UpperSum(start, wall.height_))
                              : glm::dvec2(-UpperSum(-start, wall.height_), start);
}

/**
 * @brief Applies the separating cylinder and planar trim tests to parallel full turns.
 * @param a First set of circular walls.
 * @param b Second set of circular walls.
 * @param axis Common coordinate axis, independent of direction.
 * @param scale Union diagonal in millimeters.
 * @return True for a proved slab, strict external clearance or pin-in-bore fit.
 */
bool Turns(const RoundProfile& a, const RoundProfile& b, int axis, double scale) noexcept {
    const auto& p    = *a.outer_;
    const auto& q    = *b.outer_;
    const auto  left = Slab(p, axis), right = Slab(q, axis);
    if (left.y <= right.x || right.y <= left.x) {
        return true;
    }

    /*
     * Parallel complete walls have zero tilt. The two end circles give the
     * same radial extrema as the wall. Retain the source rounding allowance
     * for both supports, then require actual containment before publishing.
     */
    const int  u = (axis + 1) % 3, v = (axis + 2) % 3;
    const auto delta = [&](int i) {
        return UpperSum(
            std::max(p.origin_[i], q.origin_[i]), -std::min(p.origin_[i], q.origin_[i]));
    };
    const double dx = delta(u), dy = delta(v);
    const auto   fits = [&](const AxialForm& pin, const AxialForm* bore) {
        if (!bore || pin.radius_ > bore->radius_) {
            return false;
        }
        const auto   center   = bore->origin_ + .5 * bore->height_ * bore->z_;
        const double eps      = std::min(1.e-11 * scale, 1.e-7) + Gamma(32) * glm::length(center);
        const double distance = std::hypot(dx, dy);
        const double span  = glm::length(Point(2. * pin.radius_, 2. * pin.radius_, pin.height_));
        const double bound = pin.radius_ + distance + Gamma(8) * (pin.radius_ + span + distance);
        return std::isfinite(bound) && std::isfinite(eps) && bound <= bore->radius_ + eps &&
               Radial(dx, dy, -UpperSum(pin.radius_, -bore->radius_), true);
    };
    if (fits(p, b.inner_) || fits(q, a.inner_)) {
        return true;
    }

    /*
     * For an annular end trim the projected outer square encloses both
     * circular trims and the walls between the caps. Apply the radial
     * box bound around the other cylinder after checking bore fits.
     */
    const auto outside = [&](const AxialForm& annulus, const AxialForm& other) {
        const auto nearest = [&](int i) {
            const double lo = std::min(annulus.origin_[i], other.origin_[i]);
            const double hi = std::max(annulus.origin_[i], other.origin_[i]);
            return std::max(0., -UpperSum(UpperSum(lo, -hi), annulus.radius_));
        };
        return Radial(nearest(u), nearest(v), other.radius_, false);
    };
    if ((a.inner_ && outside(p, q)) || (b.inner_ && outside(q, p))) {
        return true;
    }

    /*
     * The strict boundary-distance stage uses 1e-9 mm. A shared tangent
     * generator alone does not supply a separating planar face.
     */
    const double d     = std::hypot(p.origin_[u] - q.origin_[u], p.origin_[v] - q.origin_[v]);
    const double radii = p.radius_ + q.radius_;
    return std::isfinite(d) && d - radii > 1.e-9 + Gamma(8) * (d + radii);
}

/**
 * @brief Tests a box against the supporting planes and circular rims of a complete turn.
 * @param profile Circular outer wall and optional bore.
 * @param axis Cylinder coordinate axis.
 * @param box Exact box vertex extrema.
 * @return True only if the entire open box is outside the material.
 */
bool Block(const RoundProfile& profile, int axis, const Bounds& box) noexcept {
    const auto& wall = *profile.outer_;
    const auto  slab = Slab(wall, axis);
    if (slab.y <= box.first[axis] || box.second[axis] <= slab.x) {
        return true;
    }

    /*
     * The projected rectangle has its outermost point at a corner. Its
     * innermost point is the projection onto the two closed intervals.
     */
    const auto range = [&](int i) {
        const double c = wall.origin_[i];
        const double nearest =
            std::max({0., -UpperSum(c, -box.first[i]), -UpperSum(box.second[i], -c)});
        const double farthest = std::max(UpperSum(c, -box.first[i]), UpperSum(box.second[i], -c));
        return glm::dvec2(nearest, farthest);
    };
    const auto x = range((axis + 1) % 3), y = range((axis + 2) % 3);
    return Radial(x.x, y.x, wall.radius_, false) ||
           (profile.inner_ && Radial(x.y, y.y, profile.inner_->radius_, true));
}
}

/**
 * @brief Tests complete turns before the source's planar-only overlap stage.
 * @param a First retained body.
 * @param b Second retained body.
 * @param boxA First world bounds.
 * @param boxB Second world bounds.
 * @param scale Characteristic union size.
 * @return A separation proof, an unresolved overlap or an unavailable solver.
 */
ContactVerdict CylinderSeparation(
    const Body&   a,
    const Body&   b,
    const Bounds& boxA,
    const Bounds& boxB,
    double        scale) noexcept {
    const auto left = Cylinder(a), right = Cylinder(b);
    bool       apart = false;
    if (left && right && left->first == right->first) {
        apart = Turns(left->second, right->second, left->first, scale);
    } else if (left && IsAxisBox(b.Shell(), boxB)) {
        apart = Block(left->second, left->first, boxB);
    } else if (right && IsAxisBox(a.Shell(), boxA)) {
        apart = Block(right->second, right->first, boxA);
    } else {
        return ContactVerdict::UNSUPPORTED;
    }
    return apart ? ContactVerdict::YES : ContactVerdict::UNDECIDED;
}

}
