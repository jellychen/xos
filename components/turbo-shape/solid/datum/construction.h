/**
 * @file construction.h
 * @brief Builds orthonormal reference planes and their intersections.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_DATUM_CONSTRUCTION_H
#define TS_SOLID_DATUM_CONSTRUCTION_H

#include "line.h"

#include <span>

namespace XOS::TS::Solid {

/**
 * @brief Intersects two planes at the level of the midpoint of their origins.
 * @param a First plane.
 * @param b Second plane.
 * @return Line directed along the cross product of the normals.
 */
[[nodiscard]] std::optional<DatumLine> PlanesMeet(const PlaneForm& a, const PlaneForm& b) noexcept;

/**
 * @brief Solves three plane equations relative to the first origin.
 * @param a First plane.
 * @param b Second plane.
 * @param c Third plane.
 * @return Unique point outside the parallel tolerance.
 */
[[nodiscard]] std::optional<glm::dvec3>
ThreePlanes(const PlaneForm& a, const PlaneForm& b, const PlaneForm& c) noexcept;

/**
 * @brief Spans a line and an off-axis point with X along the line.
 * @param line Reference line.
 * @param p Additional point.
 * @return Orthonormal frame or no value on degenerate inputs.
 */
[[nodiscard]] std::optional<PlaneForm> PlaneThroughLineAndPoint(
    const DatumLine& line,
    glm::dvec3       p) noexcept;

/**
 * @brief Constructs the oriented plane of a triangle.
 * @param a Frame origin.
 * @param b Point on positive X.
 * @param c Point on the positive Y side.
 * @return Orthonormal frame or no value on degenerate inputs.
 */
[[nodiscard]] std::optional<PlaneForm>
PlaneThroughPoints(glm::dvec3 a, glm::dvec3 b, glm::dvec3 c) noexcept;

/**
 * @brief Spans intersecting lines or distinct parallel lines.
 * @param a Line defining the X axis.
 * @param b Other coplanar line.
 * @return Orthonormal frame or no value on degenerate inputs.
 */
[[nodiscard]] std::optional<PlaneForm> PlaneThroughLines(
    const DatumLine& a,
    const DatumLine& b) noexcept;

/**
 * @brief Bisects the smaller angle or the separation between parallel planes.
 * @param a First plane.
 * @param b Second plane.
 * @return Orthonormal frame or no value on degenerate inputs.
 */
[[nodiscard]] std::optional<PlaneForm> Midplane(const PlaneForm& a, const PlaneForm& b) noexcept;

/**
 * @brief Constructs a plane containing a given line and the reference normal.
 * @param plane Reference plane.
 * @param line Line defining the X axis.
 * @return Orthonormal frame or no value on degenerate inputs.
 */
[[nodiscard]] std::optional<PlaneForm> PlanePerpendicularThroughLine(
    const PlaneForm& plane,
    const DatumLine& line) noexcept;

/**
 * @brief Offsets a reference plane along its normal until it contains the given point.
 * @param plane Reference plane.
 * @param p Target point.
 * @return Orthonormal frame or no value on degenerate inputs.
 */
[[nodiscard]] std::optional<PlaneForm> PlaneThroughPoint(
    const PlaneForm& plane,
    glm::dvec3       p) noexcept;

/**
 * @brief Rotates both placement and axes of the plane around a world line.
 * @param plane Initial plane.
 * @param axis Rotation axis.
 * @param angle Signed radians.
 * @return Orthonormal frame or no value on degenerate inputs.
 */
[[nodiscard]] std::optional<PlaneForm>
PlaneAtAngle(const PlaneForm& plane, const DatumLine& axis, double angle) noexcept;

/**
 * @brief Orients a path datum with the dominant bend and the nearest incident wall.
 * @param origin Evaluation point.
 * @param tangent Local path tangent.
 * @param walls Incident outward normals.
 * @param directions Ordered unit tangents along the path.
 * @return Orthonormal frame or no value on degenerate inputs.
 */
[[nodiscard]] std::optional<PlaneForm> PlaneAlongPath(
    glm::dvec3                  origin,
    glm::dvec3                  tangent,
    std::span<const glm::dvec3> walls,
    std::span<const glm::dvec3> directions) noexcept;

}

#endif
