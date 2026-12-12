/**
 * @file path-bounds.cc
 * @brief Evaluates native path segment bounds for object-relative coordinates.
 */

#include "path-bounds.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace XOS::Picasso::Detail {
namespace {

/**
 * @brief Adds a cubic Bézier's interior extrema to a bound for one coordinate.
 * @param p0 Initial position.
 * @param p1 First control coordinate.
 * @param p2 Second control coordinate.
 * @param p3 Final position.
 * @param minimum Existing lower bound, updated in place.
 * @param maximum Existing upper bound, updated in place.
 */
void ExpandCubic(double p0, double p1, double p2, double p3, double& minimum, double& maximum) {
    const double a = p3 - 3.0 * p2 + 3.0 * p1 - p0;
    const double b = 2.0 * (p2 - 2.0 * p1 + p0);
    const double c = p1 - p0;

    /**
     * @brief Evaluates a derivative root strictly inside the cubic's parameter interval.
     * @param t Candidate extremum parameter.
     */
    const auto expand = [&](double t) {
        if (t > 0.0 && t < 1.0) {
            const double value = ((a * t + 1.5 * b) * t + 3.0 * c) * t + p0;
            minimum            = std::min(minimum, value);
            maximum            = std::max(maximum, value);
        }
    };
    if (a == 0.0) {
        if (b != 0.0) {
            expand(-c / b);
        }
        return;
    }
    const double determinant = b * b - 4.0 * a * c;
    if (determinant >= 0.0) {
        const double q = -0.5 * (b + std::copysign(std::sqrt(determinant), b));
        if (q != 0.0) {
            expand(q / a);
            expand(c / q);
        }
    }
}

}

/**
 * @brief Computes tight local bounds including extrema between curve endpoints.
 * @param path Input geometry with a current point on each segment.
 * @return Bounds of drawn segments or no value when none exists.
 */
std::optional<Rect> PathBounds(const Path& path) noexcept {
    Point            current;
    Point            start;
    constexpr double kInfinity = std::numeric_limits<double>::infinity();
    double           left      = kInfinity;
    double           top       = kInfinity;
    double           right     = -kInfinity;
    double           bottom    = -kInfinity;
    for (const auto& command : path.Commands()) {
        if (command.verb_ == PathVerb::MOVE) {
            start = current = command.points_[0];
            continue;
        }
        if (command.verb_ == PathVerb::CLOSE) {
            current = start;
            continue;
        }
        const bool cubic = command.IsCurve();
        const auto end   = command.points_[command.PointCount() - 1];
        left             = std::min({left, current.x_, end.x_});
        top              = std::min({top, current.y_, end.y_});
        right            = std::max({right, current.x_, end.x_});
        bottom           = std::max({bottom, current.y_, end.y_});
        if (cubic) {
            const auto controls = command.CubicPoints(current);
            const auto c1       = controls[0];
            const auto c2       = controls[1];
            ExpandCubic(current.x_, c1.x_, c2.x_, end.x_, left, right);
            ExpandCubic(current.y_, c1.y_, c2.y_, end.y_, top, bottom);
        }
        current = end;
    }
    if (left == kInfinity) {
        return std::nullopt;
    }
    return Rect{left, top, right - left, bottom - top};
}

}
