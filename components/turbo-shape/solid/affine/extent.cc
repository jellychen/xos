/**
 * @file extent.cc
 * @brief Measures boxes and planar supports along placed directions.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "extent.h"

#include "map.h"

#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {
using Point = glm::dvec3;

/**
 * @brief Checks the placement and extracts the requested unit direction.
 * @param placement Map from local to world coordinates.
 * @param axis Outer direction.
 * @param local Whether to express the result in the local frame.
 * @param error Receives refusal details.
 * @return Unit direction or no value on failure.
 */
std::optional<Point>
DirectionIn(const glm::dmat4& placement, Point axis, bool local, AxisRefusal& error) noexcept {
    error = AxisRefusal::NOT_FINITE;
    if (!Detail::Finite(axis)) {
        return {};
    }
    for (int i = 0; i < 4; ++i) {
        if (!Detail::Finite(Point(placement[i])) || !std::isfinite(placement[i].w)) {
            return {};
        }
    }
    if (local) {
        const auto inverse = InverseUnchecked(placement);
        if (!inverse) {
            error = AxisRefusal::FLAT_MAP;
            return {};
        }
        axis = glm::dmat3(*inverse) * axis;
    }
    const double squared = glm::dot(axis, axis);
    if (squared < 1.e-24) {
        error = AxisRefusal::ZERO_AXIS;
        return {};
    }
    if (!std::isfinite(squared)) {
        return {};
    }
    error = AxisRefusal::NONE;
    return axis / std::sqrt(squared);
}
}

/**
 * @brief Projects an axis-aligned box onto a line without normalizing its direction.
 * @param low First box corner.
 * @param high Opposite corner.
 * @param origin Reference for projection.
 * @param direction Projection vector.
 * @return Minimum and maximum dot products or no value on invalid inputs.
 */
std::optional<glm::dvec2>
SpanAlong(glm::dvec3 low, glm::dvec3 high, glm::dvec3 origin, glm::dvec3 direction) noexcept {
    const Point a = (low - origin) * direction, b = (high - origin) * direction;
    if (!Detail::Finite(a) || !Detail::Finite(b)) {
        return {};
    }
    const auto       l = glm::min(a, b), h = glm::max(a, b);
    const glm::dvec2 span(l.x + l.y + l.z, h.x + h.y + h.z);
    if (!std::isfinite(span.x) || !std::isfinite(span.y)) {
        return {};
    }
    return span;
}

/**
 * @brief Measures the local box width along a world axis expressed in the local frame.
 * @param low First local corner.
 * @param high Opposite local corner.
 * @param placement Local to world map.
 * @param axis Outer direction.
 * @param error Optional refusal output, ignored if null.
 * @return Width in local units or no value on failure.
 */
std::optional<double> ExtentAlong(
    glm::dvec3        low,
    glm::dvec3        high,
    const glm::dmat4& placement,
    glm::dvec3        axis,
    AxisRefusal*      error) noexcept {
    AxisRefusal status;
    const auto  direction = DirectionIn(placement, axis, true, status);
    if (direction) {
        const auto extent = SpanAlong(low, high, {}, *direction);
        if (extent && std::isfinite(extent->y - extent->x)) {
            if (error) {
                *error = AxisRefusal::NONE;
            }
            return extent->y - extent->x;
        }
        status = AxisRefusal::NOT_FINITE;
    }
    if (error) {
        *error = status;
    }
    return {};
}

/**
 * @brief Tests whether the world direction follows a local coordinate axis.
 * @param placement Local to world map.
 * @param axis World direction.
 * @param error Optional refusal output, ignored if null.
 * @return Alignment flag or no result for an invalid query.
 */
std::optional<bool>
AlongOwnAxes(const glm::dmat4& placement, glm::dvec3 axis, AxisRefusal* error) noexcept {
    AxisRefusal status;
    const auto  d = DirectionIn(placement, axis, true, status);
    if (error) {
        *error = status;
    }
    if (!d) {
        return {};
    }
    const auto v = glm::abs(*d);
    return std::max({v.x, v.y, v.z}) >= 1. - 1.e-9;
}

/**
 * @brief Measures a placed plane when its mapped normal direction is parallel to the world axis.
 * @param placement Rigid placement of the plane.
 * @param origin Local point on the plane.
 * @param normal Local normal direction.
 * @param axis Outer measurement direction.
 * @param error Optional refusal output, ignored if null.
 * @return World offset or no value when the normal does not match or the query is invalid.
 */
std::optional<double> SquarePlaneOffset(
    const glm::dmat4& placement,
    glm::dvec3        origin,
    glm::dvec3        normal,
    glm::dvec3        axis,
    AxisRefusal*      error) noexcept {
    AxisRefusal status;
    const auto  unit = DirectionIn(placement, axis, false, status);
    if (error) {
        *error = status;
    }
    if (!Detail::Finite(origin) || !Detail::Finite(normal)) {
        if (error) {
            *error = AxisRefusal::NOT_FINITE;
        }
        return {};
    }
    if (!unit) {
        return {};
    }
    const glm::dmat3 linear(placement);
    const auto       mapped = linear * normal;
    const double     length = glm::length(mapped);
    if (!(length >= 1.e-12 && std::isfinite(length)) ||
        glm::length(glm::cross(mapped / length, *unit)) > 1.e-9) {
        return {};
    }
    const double offset = glm::dot(linear * origin + Point(placement[3]), *unit);
    if (!std::isfinite(offset)) {
        if (error) {
            *error = AxisRefusal::NOT_FINITE;
        }
        return {};
    }
    return offset;
}

}
