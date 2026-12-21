/**
 * @file ellipse-distance.h
 * @brief Measures closest points over a native circular or elliptic arc.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_ELLIPSE_DISTANCE_H
#define TS_SOLID_CURVE_ELLIPSE_DISTANCE_H

#include "segment.h"
#include "spatial-ellipse.h"

#include <functional>

namespace XOS::TS::Solid {

/**
 * @brief A point, finite segment, oriented arc, infinite plane or complete ellipse.
 */
using EllipseTarget = std::variant<glm::dvec3, SpatialLine, SpatialArc, PlaneForm, SpatialEllipse>;

/**
 * @brief Nearest pair with a bound on possible improvement in model units.
 */
struct EllipseContact {
    /**
     * @brief Point on the input arc and point on the query target.
     */
    glm::dvec3 on_ellipse_, on_target_;

    /**
     * @brief Native angle in radians, Euclidean distance and residual search gap.
     */
    double parameter_, distance_, gap_;

    /**
     * @brief True when the global search met the size-relative distance tolerance.
     */
    bool certified_;
};

/**
 * @brief Measures the closest pair on at most one positive turn of an ellipse or circle.
 * @param ellipse Orthonormal frame and semiaxis lengths.
 * @param range Increasing native angles in radians.
 * @param target Closed target set in world space.
 * @param cancelled Optional polling callback invoked during subdivision.
 * @param maxSplits Upper limit on subdivisions, at most 400000.
 * @return Closest pair with certification status or no value on cancellation or invalid data.
 */
[[nodiscard]] std::optional<EllipseContact> EllipseClosest(
    const SpatialEllipse&        ellipse,
    glm::dvec2                   range,
    const EllipseTarget&         target,
    const std::function<bool()>& cancelled = {},
    std::size_t                  maxSplits = 400000);

}

#endif
