/**
 * @file parameter-map.h
 * @brief Relates a spatial edge to a clamped surface boundary by a monotone parameter map.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_PARAMETER_MAP_H
#define TS_SOLID_CURVE_PARAMETER_MAP_H

#include "curve.h"

#include <glm/vec2.hpp>

namespace XOS::TS::Solid {

/**
 * @brief A piecewise affine correspondence certified by comparing complete Bezier spans.
 * @details Use the input curve's native parameter in X and the boundary's in Y.
 * X increases, Y may run in either direction. A failed match has no segments.
 */
struct ParameterMap {
    /**
     * @brief All slope changes including the endpoints and crossed boundary knots.
     */
    std::vector<glm::dvec2> nodes_;

    /**
     * @brief Upper bound on spatial separation along the complete edge in model units.
     */
    double gap_ = 0.;

    /**
     * @brief Tests whether a correspondence was found.
     * @return True when at least one full interval is present.
     */
    [[nodiscard]] explicit operator bool() const noexcept {
        return nodes_.size() >= 2;
    }

    /**
     * @brief Maps an edge parameter to the native coordinate along the patch.
     * @param t Parameter in the closed edge interval.
     * @return Interpolated value or no value outside the domain.
     */
    [[nodiscard]] std::optional<double> Value(double t) const noexcept;

    /**
     * @brief Maps a patch coordinate back to the shared edge for welding.
     * @param s Parameter in the boundary range.
     * @return Edge coordinate or no value outside the domain.
     */
    [[nodiscard]] std::optional<double> Inverse(double s) const noexcept;
};

/**
 * @brief Matches an entire edge against a clamped isoparametric boundary.
 * @param edge Spatial edge with its original parameterization.
 * @param iso Native boundary curve in increasing surface parameter order.
 * @param reversed Whether the edge starts at the end of the boundary.
 * @param tolerance Maximum spatial separation, capped at 0.001 model units.
 * @return A checked map or an empty result when the correspondence cannot be proved.
 */
[[nodiscard]] ParameterMap
MatchBoundary(const Curve& edge, const Curve& iso, bool reversed, double tolerance = .001);

}

#endif
