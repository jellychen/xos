/**
 * @file footprint.h
 * @brief Tests whether a sketch path enters material through a planar profile.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_SKETCH_FOOTPRINT_H
#define TS_SOLID_SKETCH_FOOTPRINT_H

#include <span>
#include <glm/vec2.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Borrowed corner sequence with an implicit closing edge.
 */
using SketchLoop = std::span<const glm::dvec2>;

/**
 * @brief Borrowed outer loop followed by holes, valid for the duration of a query.
 */
using SketchRegion = std::span<const SketchLoop>;

/**
 * @brief Checks whether a polyline passes through material, including a wall thinner than the
 * margin.
 * @param path Ordered sketch points, optionally returning to the start.
 * @param regions Outer loops and holes borrowed for this call.
 * @param margin Nonnegative clearance and path closure tolerance.
 * @return True for an interior witness or a complete thin-wall crossing.
 */
[[nodiscard]] bool PathRunsInside(
    std::span<const glm::dvec2>   path,
    std::span<const SketchRegion> regions,
    double                        margin);

}

#endif
