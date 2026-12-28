/**
 * @file vertex-chamfer.h
 * @brief Cuts selected trihedral corners of a solid at three independent distances.
 * @details Adapted from SolidCraft and SolidCore vertex_chamfer. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_VERTEX_CHAMFER_H
#define TS_SOLID_BLEND_VERTEX_CHAMFER_H

#include "corner-cut.h"
#include "solid/topo/body.h"

#include <limits>

namespace XOS::TS::Solid {

/**
 * @brief Origin maps for a complete corner operation, indexed by the returned boundary.
 */
struct VertexChamferHistory {
    /**
     * @brief A new triangle or intersection edge has no single corresponding source entity.
     */
    static constexpr std::uint32_t kGenerated = std::numeric_limits<std::uint32_t>::max();

    /**
     * @brief Original face and edge indices, or kGenerated. A new edge joins its two output faces.
     */
    std::vector<std::uint32_t> faces_, edges_;

    /**
     * @brief Generated face index and its three original edges in input pick order.
     */
    std::vector<std::pair<std::uint32_t, glm::uvec3>> corners_;
};

/**
 * @brief Resolves picks and orders the three straight edges of each selected corner.
 * @param body Immutable source solid.
 * @param vertices Model points near distinct vertices, in feature order.
 * @param distances Setbacks on the edge most aligned with X, then Y, then the remaining edge.
 * @return Local geometric plans before convexity and interference checks, or no value on failure.
 */
[[nodiscard]] std::optional<std::vector<CornerCut>>
PlanVertexChamfers(const Body& body, std::span<const glm::dvec3> vertices, glm::dvec3 distances);

/**
 * @brief Removes tetrahedral corners, checking the material lost and final manifold.
 * @param body Immutable input solid.
 * @param vertices Model points selecting distinct three-edge corners.
 * @param distances Three positive setbacks in world-axis order.
 * @param history Optional source maps, updated only if every corner succeeds.
 * @return Closed edited body or an invalid handle if the operation cannot be verified.
 */
[[nodiscard]] Body ChamferVertices(
    const Body&                 body,
    std::span<const glm::dvec3> vertices,
    glm::dvec3                  distances,
    VertexChamferHistory*       history = nullptr);

}

#endif
