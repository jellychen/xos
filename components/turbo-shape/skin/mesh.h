/**
 * @file mesh.h
 * @brief Stages packed polygons in scratch memory before checking the final float mesh.
 */

#ifndef TS_SKIN_MESH_H
#define TS_SKIN_MESH_H

#include "network.h"
#include "skin.h"

namespace XOS::TS::Skin::Detail {

/**
 * @brief Collects sections and face streams in one build arena. Quads precede triangles.
 */
struct Mesh {
    /**
     * @brief Binds private buffers to a caller-owned arena.
     * @param memory Non-null allocator valid for this candidate's lifetime.
     */
    explicit Mesh(std::pmr::memory_resource* memory);

    /**
     * @brief Positions at Soup storage precision.
     */
    std::pmr::vector<glm::vec3> points_;

    /**
     * @brief Flattened four-corner loops.
     */
    std::pmr::vector<uint32_t> quads_;

    /**
     * @brief Remaining three-corner loops at junctions.
     */
    std::pmr::vector<uint32_t> triangles_;

    /**
     * @brief Validates the complete staged surface before releasing ownership.
     * @param network Original components and independent cycles to preserve.
     * @param fused Allow contact reconstruction to join separate components.
     * @return Owned mesh on success or null on topology or contact failure.
     */
    [[nodiscard]] std::shared_ptr<Soup> Publish(const Network& network, bool fused) const;
};

/**
 * @brief Builds a control cage with shared bend rings and convex branch collars.
 * @param network Validated index with mutable ring IDs.
 * @param options Band and face limits.
 * @param mesh Empty staging buffers.
 * @return CAGE for a candidate or a reason for failure.
 */
[[nodiscard]] Status Sweep(Network& network, const Options& options, Mesh& mesh);

/**
 * @brief Reconstructs intersecting spans using the union of oriented section fields.
 * @param network Validated skeleton and transported axes.
 * @param options Grid and polygon budgets.
 * @param attempt Alternative sample phase for an ambiguous cell.
 * @param mesh Empty staging buffers.
 * @return REBUILT for a candidate or a reason for failure.
 */
[[nodiscard]] Status
Reconstruct(const Network& network, const Options& options, unsigned attempt, Mesh& mesh);

}

#endif
