/**
 * @file ellipse-arc.h
 * @brief Recovers directed ellipse geometry and maps native spline parameters to angles.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_ELLIPSE_ARC_H
#define TS_SOLID_CURVE_ELLIPSE_ARC_H

#include "curve.h"

#include "solid/surface/plane.h"

namespace XOS::TS::Solid {

/**
 * @brief Stores an ellipse arc in a sketch, keeping its original travel direction.
 */
struct EllipseArc {
    /**
     * @brief Center and directed major semiaxis vector.
     */
    glm::dvec2 center_, major_;
    /**
     * @brief Positive minor-to-major ratio and signed endpoint angles in radians.
     */
    double ratio_, start_, end_;
};

/**
 * @brief Recognizes an elliptic rational quadratic with unit endpoint weights.
 * @param a Start point.
 * @param apex Middle control.
 * @param b End point.
 * @param weight Positive middle weight strictly below one.
 * @return Oriented ellipse arc or no result for a singular or nonelliptic control net.
 */
[[nodiscard]] std::optional<EllipseArc>
ConicEllipseArc(glm::dvec2 a, glm::dvec2 apex, glm::dvec2 b, double weight) noexcept;

/**
 * @brief Converts a native spline trim to increasing angle bounds of its ellipse label.
 * @param native Spline parameterization of the ellipse.
 * @param interval Native ordered parameter range.
 * @param frame Orthonormal frame of the ellipse.
 * @param radii Positive radii along the frame axes.
 * @return Unwrapped radian interval, one turn for coincident ends, or no value on failure.
 */
[[nodiscard]] std::optional<glm::dvec2> EllipseInterval(
    const Curve&     native,
    glm::dvec2       interval,
    const PlaneForm& frame,
    glm::dvec2       radii) noexcept;

}

#endif
