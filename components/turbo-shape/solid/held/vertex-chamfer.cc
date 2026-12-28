/**
 * @file vertex-chamfer.cc
 * @brief Adopts a verified vertex chamfer and its original edge provenance.
 * @details Adapted from SolidCraft vertex_chamfer. See solid/NOTICE.
 */

#include "held-kernel.h"

namespace XOS::TS::Solid {

/**
 * @brief Chamfers selected vertices at independent distances on their incident edges.
 * @param body Immutable source solid.
 * @param vertices World points near distinct corners of three straight edges.
 * @param distances Positive setbacks assigned by X, then Y, then the remaining edge.
 * @param history Optional output maps, left untouched on failure or cancellation.
 * @return Independently validated solid or no value if any corner fails.
 */
std::optional<HeldBody> HeldKernel::ChamferVertices(
    const HeldBody&             body,
    std::span<const glm::dvec3> vertices,
    glm::dvec3                  distances,
    VertexChamferHistory*       history) {
    auto candidate = Solid::ChamferVertices(body.Native(), vertices, distances, history);
    if (!candidate) {
        return {};
    }
    return HeldBody(std::move(candidate));
}

}
