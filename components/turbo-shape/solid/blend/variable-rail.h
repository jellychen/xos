/**
 * @file variable-rail.h
 * @brief Trims a refined contact rail between two processed spatial vertices.
 */

#ifndef TS_SOLID_BLEND_VARIABLE_RAIL_H
#define TS_SOLID_BLEND_VARIABLE_RAIL_H

#include "solid/curve/closest.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Projection parameters before knot snapping and the retained spatial curve.
 */
struct RailSegment {
    glm::dvec2 projected_;
    Curve curve_;
};

/**
 * @brief Applies the two processed-vertex branch of TrimRailCurves.
 * @param rail Refined polynomial cubic from the circular section generator.
 * @param start Start vertex in the positive rail direction.
 * @param end End vertex in the positive rail direction.
 * @param tolerance Spatial approximation tolerance.
 * @param solutions Optional storage for all end-vertex projections, in search order.
 * @return Trimmed segment or no value for an unsupported or failed projection.
 */
[[nodiscard]] std::optional<RailSegment> TrimVariableRail(
    const Curve& rail,glm::dvec3 start,glm::dvec3 end,double tolerance,
    std::vector<XOS::TS::Solid::CurvePoint>* solutions=nullptr);
}

#endif
