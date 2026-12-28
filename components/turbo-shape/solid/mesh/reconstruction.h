/**
 * @file reconstruction.h
 * @brief Preserves closed components and their material nesting.
 * @details C++20 adaptation of SolidCore meshfit and faceted exchange. See solid/NOTICE.
 */

#ifndef TS_SOLID_MESH_RECONSTRUCTION_H
#define TS_SOLID_MESH_RECONSTRUCTION_H

#include "solid/topo/body.h"

#include <vector>

namespace XOS::TS::Solid {

/**
 * @brief Describes the support geometry recovered from a closed source mesh.
 */
enum class ReconstructionKind {
    /**
     * @brief A certified extrusion with planes or circular walls.
     */
    ANALYTIC,
    /**
     * @brief Original facets with connected coplanar triangles joined.
     */
    FACETED
};

/**
 * @brief Immutable result with the chosen representation.
 */
struct MeshReconstruction {
    /**
     * @brief Individually outward shells in source order and containment depths.
     * Odd depths enclose voids. Even depths contribute material.
     */
    std::vector<Body>        shells_;
    std::vector<std::size_t> depth_;

    /**
     * @brief Geometry used across the complete result.
     */
    ReconstructionKind kind_ = ReconstructionKind::FACETED;

    /**
     * @brief Reads a single shell only if doing so retains the entire model.
     * @return Borrowed body or null for a multipart or hollow result.
     */
    [[nodiscard]] const Body* Single() const noexcept {
        return shells_.size() == 1 ? &shells_.front() : nullptr;
    }

    /**
     * @brief Sums signed material volume across nested components.
     * @return Material volume in cubic mm.
     */
    [[nodiscard]] double Volume() const noexcept;
};

}

#endif
