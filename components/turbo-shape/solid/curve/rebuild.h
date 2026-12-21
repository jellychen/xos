/**
 * @file rebuild.h
 * @brief Fits clamped spatial splines within a model-space displacement budget.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_REBUILD_H
#define TS_SOLID_CURVE_REBUILD_H

#include "joints.h"

namespace XOS::TS::Solid {

/**
 * @brief Four ordered spatial Bezier poles.
 */
using SpatialCubic = std::array<glm::dvec3, 4>;

/**
 * @brief Separate upper bounds at interpolation sites and over complete chords.
 */
struct FitBounds {
    /**
     * @brief Maximum discrepancy of the supplied witnesses from the corresponding fit points.
     */
    double deviation_;
    /**
     * @brief Maximum same-parameter separation from the polygon through the fit points.
     */
    double bulge_;
};

/**
 * @brief Fits a unit-domain polynomial spline by bisecting the worst interval until its bound fits.
 * @param source Clamped unit-weight spline.
 * @param degree Requested degree from one to sixteen.
 * @param tolerance Positive maximum displacement at corresponding parameters.
 * @param start Optional outgoing tangent at the start.
 * @param end Optional incoming tangent at the finish.
 * @param limit Control budget up to 4096.
 * @return Rebuilt curve and error bound, or no value for unsupported data or unmet constraints.
 */
[[nodiscard]] std::optional<CurveChange> RebuildWithin(
    const Curve&              source,
    unsigned                  degree,
    double                    tolerance,
    std::optional<glm::dvec3> start = {},
    std::optional<glm::dvec3> end   = {},
    std::size_t               limit = 4096);

/**
 * @brief Bounds fit point errors and chord deviation of connected spatial cubic pieces.
 * @param pieces Adjacent Bezier polygons sharing exact endpoints.
 * @param near Pairs of junction index and nearby observation.
 * @return Separate deviation and bulge bounds or no value on invalid input.
 */
[[nodiscard]] std::optional<FitBounds> FitSplineBounds(
    std::span<const SpatialCubic>                       pieces,
    std::span<const std::pair<std::size_t, glm::dvec3>> near = {}) noexcept;

}

#endif
