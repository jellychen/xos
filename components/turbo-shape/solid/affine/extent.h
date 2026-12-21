/**
 * @file extent.h
 * @brief Measures boxes and planar supports along placed directions.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_AFFINE_EXTENT_H
#define TS_SOLID_AFFINE_EXTENT_H

#include <optional>
#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Optional error information for an axis query with no numeric answer.
 */
enum class AxisRefusal {
    /**
     * @brief The query was evaluated, possibly with no matching plane.
     */
    NONE,
    /**
     * @brief Input or result is nonfinite.
     */
    NOT_FINITE,
    /**
     * @brief The supplied direction has no resolvable length.
     */
    ZERO_AXIS,
    /**
     * @brief The transform cannot be inverted.
     */
    FLAT_MAP
};

/**
 * @brief Projects an axis-aligned box onto a line without normalizing its direction.
 * @param low First box corner.
 * @param high Opposite corner.
 * @param origin Reference for projection.
 * @param direction Projection vector.
 * @return Minimum and maximum dot products or no value on invalid inputs.
 */
[[nodiscard]] std::optional<glm::dvec2>
SpanAlong(glm::dvec3 low, glm::dvec3 high, glm::dvec3 origin, glm::dvec3 direction) noexcept;

/**
 * @brief Measures the local box width along a world axis expressed in the local frame.
 * @param low First local corner.
 * @param high Opposite local corner.
 * @param placement Local to world map.
 * @param axis Outer direction.
 * @param error Optional refusal output, ignored if null.
 * @return Width in local units or no value on failure.
 */
[[nodiscard]] std::optional<double> ExtentAlong(
    glm::dvec3        low,
    glm::dvec3        high,
    const glm::dmat4& placement,
    glm::dvec3        axis,
    AxisRefusal*      error = nullptr) noexcept;

/**
 * @brief Tests whether the world direction follows a local coordinate axis.
 * @param placement Local to world map.
 * @param axis World direction.
 * @param error Optional refusal output, ignored if null.
 * @return Alignment flag or no result for an invalid query.
 */
[[nodiscard]] std::optional<bool>
AlongOwnAxes(const glm::dmat4& placement, glm::dvec3 axis, AxisRefusal* error = nullptr) noexcept;

/**
 * @brief Measures a placed plane when its mapped normal direction is parallel to the world axis.
 * @param placement Rigid placement of the plane.
 * @param origin Local point on the plane.
 * @param normal Local normal direction.
 * @param axis Outer measurement direction.
 * @param error Optional refusal output, ignored if null.
 * @return World offset or no value when the normal does not match or the query is invalid.
 */
[[nodiscard]] std::optional<double> SquarePlaneOffset(
    const glm::dmat4& placement,
    glm::dvec3        origin,
    glm::dvec3        normal,
    glm::dvec3        axis,
    AxisRefusal*      error = nullptr) noexcept;

}

#endif
