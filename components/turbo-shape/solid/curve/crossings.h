/**
 * @file crossings.h
 * @brief Finds spatial and projected intersections of bounded rational splines.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_CROSSINGS_H
#define TS_SOLID_CURVE_CROSSINGS_H

#include "curve.h"

namespace XOS::TS::Solid {

/**
 * @brief Retains the original spatial points even for intersections in a view.
 */
struct CurveCrossing {
    /**
     * @brief Native parameters on the first and second curve.
     */
    glm::dvec2 parameters_;
    /**
     * @brief Spatial positions on each input at the crossing.
     */
    glm::dvec3 on_a_, on_b_;
};

/**
 * @brief Intersects positive-weight splines in space or in orthographic projection.
 * @param a First continuous spline, defining output order.
 * @param b Second continuous spline.
 * @param along View direction, omitted for spatial intersection.
 * @param tolerance Positive distance threshold in model units.
 * @return Ordered crossings or no value on invalid data or exhausted subdivision work.
 */
[[nodiscard]] std::optional<std::vector<CurveCrossing>> Crossings(
    const Curve&              a,
    const Curve&              b,
    std::optional<glm::dvec3> along     = {},
    double                    tolerance = 1.e-5);

}

#endif
