/**
 * @file planar-chart.h
 * @brief Retains a plane parameterization and the integration bounds of an oriented trim.
 * @details Adapted from USD BRep SmFace and SmApiQueries. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_PLANAR_CHART_H
#define TS_SOLID_QUERY_PLANAR_CHART_H

#include "solid/curve/uv-spline.h"
#include "solid/surface/plane.h"

#include <span>

namespace XOS::TS::Solid {

/**
 * @brief Plane frame with independent UV scale and a world-space conditioning box.
 */
struct PlanarChart {
    /**
     * @brief Orthonormal parameter directions and displacement per unit parameter.
     */
    PlaneForm  frame_;
    glm::dvec2 scale_{1., 1.};

    /**
     * @brief World box enclosing the face, used for the moment origin and error scales.
     */
    glm::dvec3 low_{}, high_{};

    /**
     * @brief Lower V limit of the face UV domain for integration.
     */
    double minimum_v_ = 0.;

    /**
     * @brief Integrates the supplied oriented UV loops without tessellation or refitting.
     * @param trims Closed spline loops in XY parameter coordinates, outer counterclockwise
     * and holes clockwise. The caller supplies valid loop topology.
     * @return Area and world centroid or no value for a failed integral.
     */
    [[nodiscard]] std::optional<std::pair<double, glm::dvec3>> Properties(
        std::span<const UVSpline> trims) const;
};

}

#endif
