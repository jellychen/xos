/**
 * @file face-bridges.h
 * @brief Partitions multiply connected planar regions into simple polygon loops.
 */

#ifndef TS_TESSELLATION_FACE_BRIDGES_H
#define TS_TESSELLATION_FACE_BRIDGES_H

#include <span>
#include <vector>

#include <glm/vec3.hpp>

namespace XOS::TS::Detail {

using Contour = std::vector<unsigned>;

/**
 * @brief Retains the existing boundary edges and separates the two sides of each bridge.
 * @param points Positions indexed by the outer loop and its oppositely wound holes.
 * @param outline Boundary walk, possibly crossing the same bridge in both directions.
 * @param holes Detached interior contours not yet connected to the outer walk.
 * @param normal Oriented plane normal of the outer loop.
 * @return Simple faces using only original vertices and straight, noncrossing chords.
 * @throws std::domain_error If the region has no valid diagonal between its components.
 */
[[nodiscard]] std::vector<Contour> SplitBridges(
    std::span<const glm::dvec3> points,
    Contour                     outline,
    std::vector<Contour>        holes,
    const glm::dvec3&           normal);

}

#endif
