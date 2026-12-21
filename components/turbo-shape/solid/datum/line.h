/**
 * @file line.h
 * @brief Constructs datum lines and solves intersections in caller parameters.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_DATUM_LINE_H
#define TS_SOLID_DATUM_LINE_H

#include "solid/surface/plane.h"

#include <optional>
#include <utility>
#include <glm/vec2.hpp>

namespace XOS::TS::Solid {

/**
 * @brief A point and a direction whose scale sets the line parameter.
 */
struct DatumLine {
    /**
     * @brief World point at parameter zero and vector per parameter unit.
     */
    glm::dvec3 origin_{}, direction_{1., 0., 0.};
};

/**
 * @brief Solves for the line parameter using the supplied unscaled directions.
 * @param line World line.
 * @param origin Point on the plane.
 * @param normal Plane normal.
 * @return Crossing parameter if the solve is well conditioned.
 */
[[nodiscard]] std::optional<double>
LinePlaneCrossing(const DatumLine& line, glm::dvec3 origin, glm::dvec3 normal) noexcept;

/**
 * @brief Intersects each line with the common perpendicular plane through the other.
 * @param a First line.
 * @param b Second line.
 * @return Parameters of both closest points or no value for parallel lines.
 */
[[nodiscard]] std::optional<glm::dvec2> LineLineClosest(
    const DatumLine& a,
    const DatumLine& b) noexcept;

/**
 * @brief Intersects a parameterized line and an affine plane.
 * @param line World line.
 * @param plane Plane with two independent axes.
 * @return Finite world point or no intersection.
 */
[[nodiscard]] std::optional<glm::dvec3> LinePlanePoint(
    const DatumLine& line,
    const PlaneForm& plane) noexcept;

/**
 * @brief Places a unit line through two points separated by more than the modelling tolerance.
 * @param a First point.
 * @param b Second point.
 * @return Line originating at the first point.
 */
[[nodiscard]] std::optional<DatumLine> LineThroughPoints(glm::dvec3 a, glm::dvec3 b) noexcept;

/**
 * @brief Intersects datums using the angular tolerance at their model extent.
 * @param line World line.
 * @param plane Plane with two independent axes.
 * @return Point of intersection when the line leaves the tolerance band.
 */
[[nodiscard]] std::optional<glm::dvec3> LineMeetsPlane(
    const DatumLine& line,
    const PlaneForm& plane) noexcept;

/**
 * @brief Constructs the midpoint of the shortest connector of two datum lines.
 * @param a First line.
 * @param b Second line.
 * @return Midpoint and separation or no value for parallel datums.
 */
[[nodiscard]] std::optional<std::pair<glm::dvec3, double>> LinesClosest(
    const DatumLine& a,
    const DatumLine& b) noexcept;

}

#endif
