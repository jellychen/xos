/**
 * @file construction.cc
 * @brief Builds orthonormal reference planes and their intersections.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "construction.h"
#include "points.h"

#include <algorithm>
#include <cmath>
#include <glm/common.hpp>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {
using Point             = glm::dvec3;
constexpr double kZone  = 1.e-5;
constexpr double kReach = 50.;

/**
 * @brief Tests a model point for representable components.
 * @param p World coordinates.
 * @return True for a finite point.
 */
bool Finite(Point p) noexcept {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}

/**
 * @brief Computes the angular threshold of the default model at the given extent.
 * @param delta World box diagonal.
 * @return Sine threshold for parallel datums.
 */
double Threshold(Point delta) noexcept {
    return kZone / (kReach + std::max(kZone, glm::length(delta)));
}

/**
 * @brief Projects the X axis into the plane before forming Y.
 * @param origin Frame point.
 * @param x Axis hint.
 * @param normal Oriented plane normal.
 * @return Orthonormal frame if the axes are independent.
 */
std::optional<PlaneForm> Frame(Point origin, Point x, Point normal) noexcept {
    const auto n = UnitDirection(normal);
    if (!n || !Finite(origin)) {
        return {};
    }
    const auto y = UnitDirection(glm::cross(*n, x));
    if (!y) {
        return {};
    }
    return PlaneForm{origin, glm::cross(*y, *n), *y};
}

/**
 * @brief Resolves the plane orientation without relying on the scale of its parameters.
 * @param plane Input plane.
 * @return Unit normal if the plane is regular.
 */
std::optional<Point> Normal(const PlaneForm& plane) noexcept {
    return Finite(plane.origin_) ? UnitDirection(glm::cross(plane.du_, plane.dv_)) : std::nullopt;
}
}

/**
 * @brief Intersects two planes at the level of the midpoint of their origins.
 * @param a First plane.
 * @param b Second plane.
 * @return Line directed along the cross product of the normals.
 */
std::optional<DatumLine> PlanesMeet(const PlaneForm& a, const PlaneForm& b) noexcept {
    const auto u = Normal(a), v = Normal(b);
    if (!u || !v) {
        return {};
    }
    const auto d      = glm::cross(*u, *v);
    const auto delta  = b.origin_ - a.origin_;
    const auto length = glm::length(d);
    if (!(length > Threshold(delta))) {
        return {};
    }
    const auto axis   = d / length;
    const auto centre = .5 * a.origin_ + .5 * b.origin_;
    const auto p      = centre + (glm::dot(*u, a.origin_ - centre) * glm::cross(*v, axis) +
                             glm::dot(*v, b.origin_ - centre) * glm::cross(axis, *u)) /
                                length;
    if (!Finite(p)) {
        return {};
    }
    return DatumLine{p, axis};
}

/**
 * @brief Solves three plane equations relative to the first origin.
 * @param a First plane.
 * @param b Second plane.
 * @param c Third plane.
 * @return Unique point outside the parallel tolerance.
 */
std::optional<glm::dvec3>
ThreePlanes(const PlaneForm& a, const PlaneForm& b, const PlaneForm& c) noexcept {
    const auto u = Normal(a), v = Normal(b), w = Normal(c);
    if (!u || !v || !w) {
        return {};
    }
    const auto hi        = glm::max(glm::max(a.origin_, b.origin_), c.origin_);
    const auto lo        = glm::min(glm::min(a.origin_, b.origin_), c.origin_);
    const auto tolerance = Threshold(hi - lo);
    const auto ab = glm::cross(*u, *v), ca = glm::cross(*w, *u);
    const auto det = glm::dot(ab, *w);
    if (glm::length(ab) <= Threshold(b.origin_ - a.origin_) || glm::length(ca) <= tolerance ||
        glm::length(glm::cross(*v, *w)) <= tolerance ||
        std::abs(det) <= tolerance * glm::length(ab)) {
        return {};
    }
    const auto p =
        a.origin_ +
        (glm::dot(*v, b.origin_ - a.origin_) * ca + glm::dot(*w, c.origin_ - a.origin_) * ab) / det;
    if (!Finite(p)) {
        return {};
    }
    return p;
}

/**
 * @brief Spans a line and an off-axis point with X along the line.
 * @param line Reference line.
 * @param p Additional point.
 * @return Orthonormal frame or no value on degenerate inputs.
 */
std::optional<PlaneForm> PlaneThroughLineAndPoint(const DatumLine& line, glm::dvec3 p) noexcept {
    const auto u = UnitDirection(line.direction_);
    if (!u) {
        return {};
    }
    const auto n = glm::cross(*u, p - line.origin_);
    if (!(glm::length(n) > kZone)) {
        return {};
    }
    return Frame(line.origin_, *u, n);
}

/**
 * @brief Constructs the oriented plane of a triangle.
 * @param a Frame origin.
 * @param b Point on positive X.
 * @param c Point on the positive Y side.
 * @return Orthonormal frame or no value on degenerate inputs.
 */
std::optional<PlaneForm> PlaneThroughPoints(glm::dvec3 a, glm::dvec3 b, glm::dvec3 c) noexcept {
    const auto line = LineThroughPoints(a, b);
    return line ? PlaneThroughLineAndPoint(*line, c) : std::nullopt;
}

/**
 * @brief Spans intersecting lines or distinct parallel lines.
 * @param a Line defining the X axis.
 * @param b Other coplanar line.
 * @return Orthonormal frame or no value on degenerate inputs.
 */
std::optional<PlaneForm> PlaneThroughLines(const DatumLine& a, const DatumLine& b) noexcept {
    const auto u = UnitDirection(a.direction_), v = UnitDirection(b.direction_);
    if (!u || !v) {
        return {};
    }
    const auto n = glm::cross(*u, *v);
    if (glm::length(n) <= Threshold(b.origin_ - a.origin_)) {
        return PlaneThroughLineAndPoint(a, b.origin_);
    }
    const auto closest = LinesClosest(a, b);
    if (!closest || closest->second > kZone) {
        return {};
    }
    return Frame(a.origin_, *u, n);
}

/**
 * @brief Bisects the smaller angle or the separation between parallel planes.
 * @param a First plane.
 * @param b Second plane.
 * @return Orthonormal frame or no value on degenerate inputs.
 */
std::optional<PlaneForm> Midplane(const PlaneForm& a, const PlaneForm& b) noexcept {
    const auto u = Normal(a), v = Normal(b);
    if (!u || !v) {
        return {};
    }
    if (glm::length(glm::cross(*u, *v)) <= Threshold(b.origin_ - a.origin_)) {
        return Frame(a.origin_ + (.5 * glm::dot(b.origin_ - a.origin_, *u)) * *u, a.du_, *u);
    }
    const auto axis = PlanesMeet(a, b);
    return axis ? Frame(axis->origin_, axis->direction_, glm::dot(*u, *v) > 0. ? *u + *v : *u - *v)
                : std::nullopt;
}

/**
 * @brief Constructs a plane containing a given line and the reference normal.
 * @param plane Reference plane.
 * @param line Line defining the X axis.
 * @return Orthonormal frame or no value on degenerate inputs.
 */
std::optional<PlaneForm> PlanePerpendicularThroughLine(
    const PlaneForm& plane,
    const DatumLine& line) noexcept {
    const auto u = UnitDirection(line.direction_), v = Normal(plane);
    if (!u || !v) {
        return {};
    }
    const auto n = glm::cross(*u, *v);
    if (glm::length(n) <= Threshold(line.origin_ - plane.origin_)) {
        return {};
    }
    return Frame(line.origin_, *u, n);
}

/**
 * @brief Offsets a reference plane along its normal until it contains the given point.
 * @param plane Reference plane.
 * @param p Target point.
 * @return Orthonormal frame or no value on degenerate inputs.
 */
std::optional<PlaneForm> PlaneThroughPoint(const PlaneForm& plane, glm::dvec3 p) noexcept {
    const auto n = Normal(plane);
    if (!n) {
        return {};
    }
    return Frame(plane.origin_ + glm::dot(p - plane.origin_, *n) * *n, plane.du_, *n);
}

/**
 * @brief Rotates both placement and axes of the plane around a world line.
 * @param plane Initial plane.
 * @param axis Rotation axis.
 * @param angle Signed radians.
 * @return Orthonormal frame or no value on degenerate inputs.
 */
std::optional<PlaneForm>
PlaneAtAngle(const PlaneForm& plane, const DatumLine& axis, double angle) noexcept {
    const auto n = Normal(plane), u = UnitDirection(axis.direction_);
    if (!n || !u || !std::isfinite(angle)) {
        return {};
    }
    const auto c = std::cos(angle), s = std::sin(angle);
    const auto rotate = [&](Point p) {
        return c * p + s * glm::cross(*u, p) + ((1. - c) * glm::dot(*u, p)) * *u;
    };
    return Frame(
        axis.origin_ + rotate(plane.origin_ - axis.origin_), rotate(plane.du_), rotate(*n));
}

/**
 * @brief Orients a path datum with the dominant bend and the nearest incident wall.
 * @param origin Evaluation point.
 * @param tangent Local path tangent.
 * @param walls Incident outward normals.
 * @param directions Ordered unit tangents along the path.
 * @return Orthonormal frame or no value on degenerate inputs.
 */
std::optional<PlaneForm> PlaneAlongPath(
    glm::dvec3                  origin,
    glm::dvec3                  tangent,
    std::span<const glm::dvec3> walls,
    std::span<const glm::dvec3> directions) noexcept {
    const auto x = UnitDirection(tangent);
    if (!x || directions.size() < 2) {
        return {};
    }
    const auto limit = Threshold({});
    Point      best{}, total{};
    /*
     * Fold bends into the hemisphere of the widest turn. This avoids
     * cancelling equal turns of opposite sign along an S-shaped path.
     */
    for (std::size_t i = 1; i < directions.size(); ++i) {
        const auto turn = glm::cross(directions[i - 1], directions[i]);
        if (!Finite(turn)) {
            return {};
        }
        if (glm::dot(turn, turn) >= glm::dot(best, best)) {
            best = turn;
        }
    }
    for (std::size_t i = 1; i < directions.size(); ++i) {
        const auto turn = glm::cross(directions[i - 1], directions[i]);
        total += glm::dot(turn, best) < 0. ? -turn : turn;
    }
    if (!(glm::length(total) > limit)) {
        return {};
    }
    const auto axis  = glm::normalize(total);
    double     first = 0., sum = 0.;
    for (std::size_t i = 1; i < directions.size(); ++i) {
        const auto a = directions[i - 1], b = directions[i];
        const auto angle = std::atan2(glm::dot(glm::cross(a, b), axis), glm::dot(a, b));
        if (first == 0. && std::abs(angle) > limit) {
            first = angle;
        }
        sum += angle;
    }
    auto n = glm::cross(*x, (std::abs(sum) <= limit ? first : sum) < 0. ? -axis : axis);
    if (!(glm::length(n) > limit)) {
        return {};
    }
    n                = glm::normalize(n);
    double alignment = .5;
    for (auto wall : walls) {
        const auto w = UnitDirection(wall);
        if (w && std::abs(glm::dot(n, *w)) >= std::abs(alignment)) {
            alignment = glm::dot(n, *w);
        }
    }
    return Frame(origin, *x, alignment < 0. ? -n : n);
}

}
