/**
 * @file line.cc
 * @brief Constructs datum lines and solves intersections in caller parameters.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "line.h"
#include "points.h"

#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {
constexpr double kZero  = 1.e-12;
constexpr double kZone  = 1.e-5;
constexpr double kReach = 50.;

/**
 * @brief Normalizes a common perpendicular in the order used by SmVector3d.
 * @param v Cross product of finite directions.
 * @return Unit vector, absent for a singular or unrepresentable input.
 */
std::optional<glm::dvec3> UnitNormal(glm::dvec3 v) noexcept {
    const auto square = glm::dot(v, v);
    if (square < 1.e-24 || !std::isfinite(square)) {
        return {};
    }
    return v / std::sqrt(square);
}
}

/**
 * @brief Solves for the line parameter using the supplied unscaled directions.
 * @param line World line.
 * @param origin Point on the plane.
 * @param normal Plane normal.
 * @return Crossing parameter if the solve is well conditioned.
 */
std::optional<double>
LinePlaneCrossing(const DatumLine& line, glm::dvec3 origin, glm::dvec3 normal) noexcept {
    const auto v    = line.direction_;
    const auto size = std::max({std::abs(v.x), std::abs(v.y), std::abs(v.z)});
    const auto den  = glm::dot(v, normal);
    if (!(glm::dot(v, v) >= 1.e-24 && glm::dot(normal, normal) >= 1.e-24 &&
          std::abs(den) >= kZero * size + 1.e-24 && std::isfinite(den))) {
        return {};
    }
    const auto offset = -glm::dot(normal, origin);
    const auto t      = -(offset + glm::dot(line.origin_, normal)) / den;
    if (!std::isfinite(t)) {
        return {};
    }
    return t;
}

/**
 * @brief Intersects each line with the common perpendicular plane through the other.
 * @param a First line.
 * @param b Second line.
 * @return Parameters of both closest points or no value for parallel lines.
 */
std::optional<glm::dvec2> LineLineClosest(const DatumLine& a, const DatumLine& b) noexcept {
    const auto axis = UnitNormal(glm::cross(a.direction_, b.direction_));
    if (!axis) {
        return {};
    }
    const auto p = UnitNormal(glm::cross(*axis, b.direction_)),
               q = UnitNormal(glm::cross(*axis, a.direction_));
    if (!p || !q) {
        return {};
    }
    const auto t = LinePlaneCrossing(a, b.origin_, *p), s = LinePlaneCrossing(b, a.origin_, *q);
    if (!t || !s) {
        return {};
    }
    return glm::dvec2{*t, *s};
}

/**
 * @brief Intersects a parameterized line and an affine plane.
 * @param line World line.
 * @param plane Plane with two independent axes.
 * @return Finite world point or no intersection.
 */
std::optional<glm::dvec3> LinePlanePoint(const DatumLine& line, const PlaneForm& plane) noexcept {
    const auto t = LinePlaneCrossing(line, plane.origin_, glm::cross(plane.du_, plane.dv_));
    if (!t) {
        return {};
    }
    const auto p = line.origin_ + *t * line.direction_;
    if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
        return {};
    }
    return p;
}

/**
 * @brief Places a unit line through two points separated by more than the modelling tolerance.
 * @param a First point.
 * @param b Second point.
 * @return Line originating at the first point.
 */
std::optional<DatumLine> LineThroughPoints(glm::dvec3 a, glm::dvec3 b) noexcept {
    const auto u = UnitDirection(b - a);
    if (!u || !(glm::distance(a, b) > kZone)) {
        return {};
    }
    return DatumLine{a, *u};
}

/**
 * @brief Intersects datums using the angular tolerance at their model extent.
 * @param line World line.
 * @param plane Plane with two independent axes.
 * @return Point of intersection when the line leaves the tolerance band.
 */
std::optional<glm::dvec3> LineMeetsPlane(const DatumLine& line, const PlaneForm& plane) noexcept {
    const auto u      = UnitDirection(line.direction_),
               n      = UnitDirection(glm::cross(plane.du_, plane.dv_));
    const auto extent = kReach + std::max(kZone, glm::distance(line.origin_, plane.origin_));
    if (!u || !n || std::abs(glm::dot(*u, *n)) * extent <= kZone) {
        return {};
    }
    const auto p =
        line.origin_ + *u * (glm::dot(plane.origin_ - line.origin_, *n) / glm::dot(*u, *n));
    if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
        return {};
    }
    return p;
}

/**
 * @brief Constructs the midpoint of the shortest connector of two datum lines.
 * @param a First line.
 * @param b Second line.
 * @return Midpoint and separation or no value for parallel datums.
 */
std::optional<std::pair<glm::dvec3, double>> LinesClosest(
    const DatumLine& a,
    const DatumLine& b) noexcept {
    const auto u = UnitDirection(a.direction_), v = UnitDirection(b.direction_);
    const auto extent = kReach + std::max(kZone, glm::distance(a.origin_, b.origin_));
    if (!u || !v || glm::length(glm::cross(*u, *v)) * extent <= kZone) {
        return {};
    }
    const auto t = LineLineClosest({a.origin_, *u}, {b.origin_, *v});
    if (!t) {
        return {};
    }
    const auto p = a.origin_ + t->x * *u, q = b.origin_ + t->y * *v;
    const auto gap = glm::distance(p, q);
    if (!std::isfinite(gap)) {
        return {};
    }
    return std::pair{.5 * p + .5 * q, gap};
}

}
