/**
 * @file path.h
 * @brief Constructs spatial arcs and locates datums on native curves and shared edges.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_DATUM_PATH_H
#define TS_SOLID_DATUM_PATH_H

#include "line.h"

#include "solid/curve/measure.h"
#include "solid/topo/boundary.h"

namespace XOS::TS::Solid {

/**
 * @brief Describes the oriented circle supporting a native quadratic arc.
 */
struct DatumCircle {
    /**
     * @brief Center and unit rotation axis following increasing parameter.
     */
    glm::dvec3 center_, axis_;
    /**
     * @brief Positive radius in model units.
     */
    double radius_;
};

/**
 * @brief Builds an oriented rational arc on the unit knot interval.
 * @param center Circle center.
 * @param normal Nonzero rotation axis.
 * @param radius Positive circle radius.
 * @param start Start point defining an in-plane radial direction.
 * @param sweep Positive radians up to one revolution.
 * @return Quadratic spline or no value for invalid geometry.
 */
[[nodiscard]] std::optional<Curve>
ArcCurve(glm::dvec3 center, glm::dvec3 normal, double radius, glm::dvec3 start, double sweep);

/**
 * @brief Constructs the oriented arc passing through three distinct points in order.
 * @param start First point.
 * @param via Intermediate point.
 * @param end Last point.
 * @return Rational arc or no value for a singular configuration.
 */
[[nodiscard]] std::optional<Curve> ArcThrough(glm::dvec3 start, glm::dvec3 via, glm::dvec3 end);

/**
 * @brief Recognizes circular quadratic pieces by their homogeneous controls.
 * @param curve Borrowed spatial spline.
 * @return Oriented circle or no value when the control polygon fails certification.
 */
[[nodiscard]] std::optional<DatumCircle> CurveCircle(const Curve& curve) noexcept;

/**
 * @brief Finds the circle of a shared edge.
 * @param shell Borrowed boundary.
 * @param edge Shared edge index.
 * @return Oriented circle or no value for a missing or noncircular edge.
 */
[[nodiscard]] std::optional<DatumCircle> EdgeCircle(
    const Boundary& shell,
    std::size_t     edge) noexcept;

/**
 * @brief Checks a straight edge against every positive-weight control.
 * @param shell Borrowed boundary.
 * @param edge Shared edge index.
 * @return Oriented supporting line or no value for invalid or curved geometry.
 */
[[nodiscard]] std::optional<DatumLine> EdgeLine(const Boundary& shell, std::size_t edge) noexcept;

/**
 * @brief Validates the whole connected path and selects the incoming piece at a join.
 * @param pieces Nonempty chain borrowed for the duration of the call.
 * @param fraction Fraction of total arc length in the closed unit interval.
 * @return Point and unit tangent or no value for a gap, invalid length or undefined direction.
 */
[[nodiscard]] std::optional<DatumLine> PointAlongCurves(
    std::span<const CurveInterval> pieces,
    double                         fraction);

/**
 * @brief Samples a shared edge by physical length in its stored orientation.
 * @param shell Borrowed boundary.
 * @param edge Shared edge index.
 * @param fraction Fraction of length in the closed unit interval.
 * @return Point and unit tangent or no value for invalid or singular geometry.
 */
[[nodiscard]] std::optional<DatumLine>
PointAlongEdge(const Boundary& shell, std::size_t edge, double fraction) noexcept;

}

#endif
