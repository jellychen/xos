/**
 * @file join.h
 * @brief Joins spatial splines and assembles oriented chains of planar Bezier pieces.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_JOIN_H
#define TS_SOLID_CURVE_JOIN_H

#include "joints.h"

namespace XOS::TS::Solid {

/**
 * @brief Planar Bezier controls in traversal order.
 */
using BezierPolygon = std::vector<glm::dvec2>;

/**
 * @brief Retains input provenance even when an individual chain cannot be represented.
 */
struct BezierChain {
    /**
     * @brief Input index and whether to traverse the piece in reverse.
     */
    std::vector<std::pair<std::size_t, bool>> pieces_;
    /**
     * @brief Joined spline and displacement budget on the reconstructed intervals.
     */
    std::optional<CurveChange> joined_;
};

/**
 * @brief Joins either end of two spatial splines while preserving the first input direction.
 * @param a First input spline.
 * @param b Second input spline.
 * @param tolerance Positive maximum distance between meeting endpoints.
 * @return Merged spline or no value when neither orientation is compatible.
 */
[[nodiscard]] std::optional<Curve> JoinCurves(const Curve& a, const Curve& b, double tolerance);

/**
 * @brief Joins ordered planar Bezier pieces with knot widths proportional to endpoint speeds.
 * @param pieces Connected polygons of one degree.
 * @param tolerance Maximum displacement at corresponding parameters.
 * @return Joined spline and displacement bound or no value on incompatible input.
 */
[[nodiscard]] std::optional<CurveChange> JoinBezierPieces(
    std::span<const BezierPolygon> pieces,
    double                         tolerance);

/**
 * @brief Orders loose pieces into smooth chains and joins each one independently.
 * @param pieces Unordered planar Bezier polygons.
 * @param tolerance Endpoint matching and reconstruction tolerance.
 * @return Every input exactly once with traversal senses and optional joined curves.
 */
[[nodiscard]] std::vector<BezierChain> JoinBezierChains(
    std::span<const BezierPolygon> pieces,
    double                         tolerance);

}

#endif
