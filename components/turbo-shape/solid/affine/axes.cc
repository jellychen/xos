/**
 * @file axes.cc
 * @brief Builds stable local directions and rotations for placed geometry.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "axes.h"

#include "solid/datum/points.h"
#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <limits>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {
using Point = glm::dvec3;

/**
 * @brief Measures the largest absolute coordinate.
 * @param v Input vector.
 * @return Infinity norm.
 */
double Largest(Point v) noexcept {
    return std::max({std::abs(v.x), std::abs(v.y), std::abs(v.z)});
}

/**
 * @brief Normalizes a resolvable direction with scaling for large coordinates.
 * @param v Source direction.
 * @return Unit vector or no value for lengths below 1e-12.
 */
std::optional<Point> Resolved(Point v) noexcept {
    if (glm::dot(v, v) < 1.e-24) {
        return {};
    }
    return UnitDirection(v);
}
}

/**
 * @brief Orients a finite undirected axis without changing its magnitude.
 * @param direction Finite direction.
 * @return Direction with the first dominant component positive.
 */
glm::dvec3 CanonicalAxisDirection(glm::dvec3 direction) noexcept {
    const double cutoff = Largest(direction) * (1. - 1.e-9);
    for (int i = 0; i < 3; ++i) {
        if (std::abs(direction[i]) >= cutoff) {
            return direction[i] < 0. ? -direction : direction;
        }
    }
    return direction;
}

/**
 * @brief Normalizes and orients an axis.
 * @param direction Axis vector.
 * @param minimum Exclusive lower length bound.
 * @return Canonical unit vector or no value for an invalid length.
 */
std::optional<glm::dvec3> UnitAxisDirection(glm::dvec3 direction, double minimum) noexcept {
    const auto length = glm::length(direction);
    if (!(minimum >= 0. && length > minimum && std::isfinite(length))) {
        return {};
    }
    return CanonicalAxisDirection(direction / length);
}

/**
 * @brief Flips a direction only when its angle to the reference is obtuse.
 * @param direction Vector to orient.
 * @param like Reference vector.
 * @return Original magnitude with matching sense, or no value for degenerate vectors.
 */
std::optional<glm::dvec3> SameSense(glm::dvec3 direction, glm::dvec3 like) noexcept {
    if (!(glm::dot(direction, direction) > 1.e-24 && glm::dot(like, like) > 1.e-24 &&
          Detail::Finite(direction) && Detail::Finite(like))) {
        return {};
    }
    const double dot = glm::dot(direction / Largest(direction), like / Largest(like));
    return dot < 0. ? -direction : direction;
}

/**
 * @brief Measures a signed planar turn with a positive half turn.
 * @param normal Unit plane normal.
 * @param start Initial unit tangent.
 * @param end Final unit tangent.
 * @return Radians or no value for an invalid orthonormal configuration.
 */
std::optional<double>
SignedUnitAngle(glm::dvec3 normal, glm::dvec3 start, glm::dvec3 end) noexcept {
    for (auto v : {normal, start, end}) {
        if (!(std::abs(glm::dot(v, v) - 1.) <= 1.e-9)) {
            return {};
        }
    }
    if (std::abs(glm::dot(normal, start)) > 1.e-9 || std::abs(glm::dot(normal, end)) > 1.e-9) {
        return {};
    }
    const double c = std::clamp(glm::dot(start, end), -1., 1.);
    const double s = glm::dot(normal, glm::cross(start, end));
    return c < 0. && std::abs(s) < 1.e-12 ? std::numbers::pi : std::atan2(s, c);
}

/**
 * @brief Removes small coordinates before independently normalizing the two axes.
 * @param x First axis.
 * @param y Second axis.
 * @param noise Nonnegative absolute cutoff.
 * @return Independent unit directions or no value for a collapsed frame.
 */
std::optional<PlaneAxes> AxisSquaredAxes(glm::dvec3 x, glm::dvec3 y, double noise) noexcept {
    if (!(std::isfinite(noise) && noise >= 0.)) {
        return {};
    }
    const auto clean = [&](Point p) {
        for (int i = 0; i < 3; ++i) {
            if (std::abs(p[i]) < noise) {
                p[i] = 0.;
            }
        }
        return Resolved(p);
    };
    const auto a = clean(x), b = clean(y);
    if (!a || !b || !Resolved(glm::cross(*a, *b))) {
        return {};
    }
    return PlaneAxes{*a, *b};
}

/**
 * @brief Finds the least rotation between nonzero directions.
 * @param from Source vector.
 * @param to Target vector.
 * @return Unit axis and angle in zero through pi or no value for invalid vectors.
 */
std::optional<AxisTurn> TurnBetween(glm::dvec3 from, glm::dvec3 to) noexcept {
    const auto a = UnitDirection(from), b = UnitDirection(to);
    if (!a || !b) {
        return {};
    }
    const auto   cross = glm::cross(*a, *b);
    const double sine  = glm::length(cross);
    const double angle = std::atan2(sine, glm::dot(*a, *b));
    if (sine > 8. * std::numeric_limits<double>::epsilon()) {
        return AxisTurn{cross / sine, angle};
    }
    const Point reference = std::abs(from.x) < .9 ? Point(1., 0., 0.) : Point(0., 1., 0.);
    auto        axis      = Resolved(glm::cross(*a, reference));
    if (!axis) {
        axis = Resolved(glm::cross(*a, Point(0., 0., 1.)));
    }
    if (!axis) {
        return {};
    }
    return AxisTurn{*axis, angle};
}

/**
 * @brief Composes a local rotation followed by a world rotation.
 * @param first Initial rotation.
 * @param world Rotation applied second in world coordinates.
 * @return Combined axis and angle or no value for invalid rotations.
 */
std::optional<AxisTurn> ComposeTurn(const AxisTurn& first, const AxisTurn& world) noexcept {
    const auto a = UnitDirection(first.axis_), b = UnitDirection(world.axis_);
    if (!a || !b || !std::isfinite(first.angle_) || !std::isfinite(world.angle_)) {
        return {};
    }
    if (*a == *b || *a == -*b) {
        const double sum = first.angle_ + (*a == *b ? world.angle_ : -world.angle_);
        if (!std::isfinite(sum)) {
            return {};
        }
        return AxisTurn{*a, sum};
    }
    if (first.angle_ == 0.) {
        return AxisTurn{*b, world.angle_};
    }

    /*
     * The world quaternion multiplies on the left. Keep the scalar sign
     * when extracting the angle to distinguish complementary turns.
     */
    const auto   f = first.angle_ * .5, w = world.angle_ * .5;
    const Point  u = *a * std::sin(f), v = *b * std::sin(w);
    const double c = std::cos(f), d = std::cos(w);
    const auto   vector = d * u + c * v + glm::cross(v, u);
    const auto   axis   = UnitDirection(vector);
    if (!axis) {
        return AxisTurn{*b, 0.};
    }
    return AxisTurn{*axis, 2. * std::atan2(glm::length(vector), c * d - glm::dot(v, u))};
}

}
