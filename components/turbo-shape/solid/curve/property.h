/**
 * @file property.h
 * @brief Searches bounded curves for local speed and curvature radius minima.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_PROPERTY_H
#define TS_SOLID_CURVE_PROPERTY_H

#include "rebuild.h"

namespace XOS::TS::Solid {

/**
 * @brief Objective minimized by local curve property analysis.
 */
enum class CurveProperty {
    /**
     * @brief Squared length of the first derivative in native parameter units.
     */
    SPEED_SQUARED,
    /**
     * @brief Positive osculating radius in model units, undefined at straight or stationary points.
     */
    RADIUS
};

/**
 * @brief Local result with the original solver value and an independent final evaluation.
 */
struct PropertyMinimum {
    /**
     * @brief Candidate parameter and objective at that parameter.
     */
    double parameter_, value_;

    /**
     * @brief Solver record, which can predate the last bracket refinement.
     */
    double solver_value_;
};

/**
 * @brief Runs the bounded SMLib property solver on a rational spline.
 * @param curve Native rational spline borrowed during the search.
 * @param property Quantity to minimize.
 * @param seed Initial parameter inside the requested interval.
 * @param interval Optional subinterval of the native domain.
 * @return A local candidate, including a possible boundary, or no value on evaluation failure.
 */
[[nodiscard]] std::optional<PropertyMinimum> LocalCurveMinimum(
    const Curve&              curve,
    CurveProperty             property,
    double                    seed,
    std::optional<glm::dvec2> interval = {}) noexcept;

/**
 * @brief Runs the polynomial branch directly on a unit-domain cubic Bezier control polygon.
 * @param cubic Cartesian controls in traversal order.
 * @param property Quantity to minimize.
 * @param seed Initial parameter inside the requested interval.
 * @param interval Search interval within the unit domain.
 * @return A local candidate or no value for invalid input or a singular solve.
 */
[[nodiscard]] std::optional<PropertyMinimum> LocalCubicMinimum(
    const SpatialCubic& cubic,
    CurveProperty       property,
    double              seed,
    glm::dvec2          interval = {0., 1.}) noexcept;

}

#endif
