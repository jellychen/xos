/**
 * @file flat-edges.h
 * @brief Refines straight edges of closed body tessellations.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_TESSELLATION_FLAT_EDGES_H
#define TS_SOLID_TESSELLATION_FLAT_EDGES_H

#include "render-mesh.h"

#include <cstddef>
#include <optional>

namespace XOS::TS::Solid {

class Body;

/**
 * @brief Refines planar chords and straight rulings of a closed display mesh in up to five passes.
 * @param source Mesh from the same body with its original weld and face correspondence.
 * @param body Owning solid snapshot.
 * @param maxEdge Positive target edge length in model units.
 * @param maxVertices Total attribute vertex budget, including both sides of seams.
 * @return Refined closed mesh, or no value on no change, invalid input or failed validation.
 */
[[nodiscard]] std::optional<RenderMesh> SubdivideFlatEdges(
    const RenderMesh& source,
    const Body&       body,
    double            maxEdge,
    std::size_t       maxVertices);

}

#endif
