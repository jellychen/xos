/**
 * @file geometry.h
 * @brief Double-precision measurements shared by sculpt kernels and their spatial index.
 */

#ifndef TS_SCULPTER_GEOMETRY_H
#define TS_SCULPTER_GEOMETRY_H

#include "surface/mesh.h"

#include <cmath>

namespace XOS::TS::Sculpter::Detail {

/**
 * @brief Loads a position without narrowing a double-precision surface.
 * @param mesh Immutable source for this sample.
 * @param vertex Live vertex in the source topology.
 * @return Position in model coordinates.
 */
[[nodiscard]] inline glm::dvec3 Position(const Surface::Mesh& mesh, Surface::Vertex vertex) {
    const auto& point = mesh.GetPosition(vertex);
    return {point[0], point[1], point[2]};
}

/**
 * @brief Bounds the squared diameter of a face for midpoint and ray queries.
 * @param mesh Indexed geometry.
 * @param face A live manifold polygon.
 * @return Squared diagonal of the polygon bounds.
 */
[[nodiscard]] inline double FaceExtentSquared(const Surface::Mesh& mesh, Surface::Face face) {
    const auto first = mesh.GetHalfedge(face);
    auto       lo = Position(mesh, mesh.ToVertex(first)), hi = lo;
    for (auto side = mesh.NextHalfedge(first); side != first; side = mesh.NextHalfedge(side)) {
        const auto point = Position(mesh, mesh.ToVertex(side));
        lo               = glm::min(lo, point);
        hi               = glm::max(hi, point);
    }
    return glm::dot(hi - lo, hi - lo);
}

/**
 * @brief Rejects nonfinite components before projection or storage.
 * @param vector Position or vector in the mesh frame.
 * @return True when each component is finite.
 */
[[nodiscard]] inline bool IsFinite(const glm::dvec3& vector) noexcept {
    return std::isfinite(vector.x) && std::isfinite(vector.y) && std::isfinite(vector.z);
}

}

#endif
