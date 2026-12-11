/**
 * @file gradient-geometry.cc
 * @brief Gradient curve coordinates for linear, two-circle radial and conic sources.
 */

#include "gradient-geometry.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace XOS::Picasso::Detail {

/**
 * @brief Projects a pixel onto a straight gradient axis.
 * @param sample Sample position.
 * @param from Gradient start.
 * @param to Gradient end.
 * @return Projected fraction of the axis.
 */
double LinearPosition(Point sample, Point from, Point to) noexcept {
    const double dx      = to.x_ - from.x_;
    const double dy      = to.y_ - from.y_;
    const double squared = dx * dx + dy * dy;
    return squared == 0.0 ? 0.0
                          : ((sample.x_ - from.x_) * dx + (sample.y_ - from.y_) * dy) / squared;
}

/**
 * @brief Intersects a moving circle with the sample, preferring the later root.
 * @param sample Sample position.
 * @param from Initial circle center.
 * @param fromRadius Initial radius.
 * @param to Final circle center.
 * @param toRadius Final radius.
 * @return Position on the visible cone, or NaN outside the cone.
 */
double
RadialPosition(Point sample, Point from, double fromRadius, Point to, double toRadius) noexcept {
    /*
     * Expand the squared distance to the moving center, minus the squared radius.
     * The quadratic is a*t*t - 2*b*t + c = 0.
     */
    const double px = sample.x_ - from.x_;
    const double py = sample.y_ - from.y_;
    const double dx = to.x_ - from.x_;
    const double dy = to.y_ - from.y_;
    const double dr = toRadius - fromRadius;
    /*
     * With coincident centers the nonnegative circle radius equals the distance to the sample.
     * Expanding and shrinking concentric cones both have this single visible solution.
     */
    if (dx == 0 && dy == 0 && dr != 0) {
        return (std::sqrt(px * px + py * py) - fromRadius) / dr;
    }
    const double   a        = dx * dx + dy * dy - dr * dr;
    const double   b        = px * dx + py * dy + fromRadius * dr;
    const double   c        = px * px + py * py - fromRadius * fromRadius;
    constexpr auto kOutside = std::numeric_limits<double>::quiet_NaN();

    /*
     * A cone tangent to its own centerline reduces to a linear equation.
     */
    if (a == 0.0) {
        const double root = b == 0.0 ? kOutside : c / (2.0 * b);
        return fromRadius + root * dr >= 0.0 ? root : kOutside;
    }
    const double discriminant = std::fma(-a, c, b * b);
    if (discriminant < 0.0) {
        return kOutside;
    }

    /*
     * Calculate one root with magnitudes adding and recover the other by
     * their product. This avoids cancellation near a cone boundary.
     */
    const double q       = b + std::copysign(std::sqrt(discriminant), b);
    const double first   = q / a;
    const double second  = q == 0.0 ? first : c / q;
    const double later   = std::max(first, second);
    const double earlier = std::min(first, second);
    if (fromRadius + later * dr >= 0.0) {
        return later;
    }
    return fromRadius + earlier * dr >= 0.0 ? earlier : kOutside;
}

/**
 * @brief Maps a ray to its clockwise angular position.
 * @param sample Sample position.
 * @param center Gradient center.
 * @param start Starting direction in radians.
 * @return One complete revolution is one unit.
 */
double ConicPosition(Point sample, Point center, double start) noexcept {
    const double angle = std::atan2(sample.y_ - center.y_, sample.x_ - center.x_);
    return (angle - start) / (2.0 * std::numbers::pi);
}

}
