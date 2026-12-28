/**
 * @file projection-net.h
 * @brief Shares homogeneous interval clipping between drawing and splitting.
 * @details C++20 adaptation of SolidCore projection. See solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_PROJECTION_NET_H
#define TS_SOLID_CURVE_PROJECTION_NET_H

#include "planar-projection.h"

namespace XOS::TS::Solid {

namespace Detail {

/**
 * @brief Raises selected interior multiplicities in increasing parameter order.
 * @param degree Positive spline degree.
 * @param knots Full clamped knots.
 * @param controls Homogeneous poles.
 * @param cuts Strictly increasing existing interior knots.
 * @return Shared refined net or no value when insertion would exceed its bounds.
 */
std::optional<CurveData> RefineDrawing(
    unsigned                    degree,
    std::span<const double>     knots,
    std::span<const glm::dvec4> controls,
    std::span<const double>     cuts);

/**
 * @brief Certifies a whole line or circular arc before the spline fallback.
 * @param curve Source spline with native parameters.
 * @param range Ordered interval.
 * @param forward Whether traversal follows the parameter.
 * @param ends Evaluated endpoints in traversal order.
 * @param plane Orthonormal target.
 * @param tolerance Absolute reading tolerance.
 * @param work Remaining analytic budget, including radial checks.
 * @return Single certified primitive or no value.
 */
std::optional<PlanarPiece> ReadPrimitive(
    const Curve&       curve,
    glm::dvec2         range,
    bool               forward,
    const SpatialLine& ends,
    const PlaneForm&   plane,
    double             tolerance,
    std::size_t&       work);

/**
 * @brief Charges optional joint removal by the number of interior joints times controls.
 * @param spline Source planar control record.
 * @return Saturating cost in shared control visits.
 */
std::size_t MergeCost(const ProjectedSpline& spline) noexcept;

/**
 * @brief Fits each explicit spline to the requested per-piece control allowance.
 * @param spline Explicit input.
 * @param limit Maximum number of controls per piece.
 * @param merge Attempt to restore smooth polynomial joints.
 * @return Clamped records or no value on invalid inputs.
 */
std::optional<std::vector<ProjectedSpline>>
DrawingSpans(const ProjectedSpline& spline, std::size_t limit, bool merge);

/**
 * @brief Extracts a clamped interval with independent left and right knot ratios.
 * @param degree Degree up to 32.
 * @param knots Validated nondecreasing full knots.
 * @param controls Finite positive-weight poles.
 * @param range Ordered native interval.
 * @return Local clamped net or no value on failure.
 */
[[nodiscard]] std::optional<CurveData> ClipProjection(
    unsigned                    degree,
    std::span<const double>     knots,
    std::span<const glm::dvec4> controls,
    glm::dvec2                  range);

/**
 * @brief Lifts explicit planar controls without rescaling weights.
 * @param spline Explicit planar controls and knots.
 * @return Homogeneous controls or no value for malformed records.
 */
[[nodiscard]] std::optional<std::vector<glm::dvec4>> LiftProjection(const ProjectedSpline& spline);

/**
 * @brief Restores planar controls after insertion.
 * @param data Clamped homogeneous interval.
 * @param rational Preserve explicit weights.
 * @return Explicit planar record.
 */
[[nodiscard]] ProjectedSpline PlanarNet(CurveData data, bool rational);

}

}

#endif
