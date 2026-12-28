/**
 * @file projected-spline.h
 * @brief Preserves explicit and implicit metadata in planar control projections.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_PROJECTED_SPLINE_H
#define TS_SOLID_CURVE_PROJECTED_SPLINE_H

#include "circular-arc.h"
#include "linear-image.h"
#include "projected-conic.h"
#include "projected-ellipse.h"

namespace XOS::TS::Solid {

/**
 * @brief Stores a sketch control spline together with its original degree request.
 */
struct ProjectedSpline {
    /**
     * @brief Cartesian poles in target coordinates.
     */
    std::vector<glm::dvec2> points_;
    /**
     * @brief Full evaluation knot vector and optional original weights.
     */
    std::vector<double> knots_, weights_;
    /**
     * @brief Requested degree, potentially larger than the available uniform degree.
     */
    unsigned degree_ = 0;
    /**
     * @brief True if the source had implicit clamped uniform knots.
     */
    bool implicit_ = false;
};

/**
 * @brief Complete planar image classified by its exact geometric representation.
 */
using SketchProjection = std::
    variant<glm::dvec2, PlanarLine, ProjectedSpline, ProjectedConic, ProjectedEllipse, CircularArc>;
}

#endif
