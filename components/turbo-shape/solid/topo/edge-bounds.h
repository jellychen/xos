/**
 * @file edge-bounds.h
 * @brief Bounds a shared edge between native vertices.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_EDGE_BOUNDS_H
#define TS_SOLID_TOPO_EDGE_BOUNDS_H

#include "body.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Encloses a bounded spline or straight segment in world space.
 * @param body Retained solid.
 * @param edge Native edge number.
 * @return Minimum and maximum coordinates, absent on failed refinement.
 */
[[nodiscard]] std::optional<std::pair<glm::dvec3, glm::dvec3>> EdgeBounds(
    const Body& body,
    std::size_t edge);

}

#endif
