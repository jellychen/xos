/**
 * @file surface.h
 * @brief Indexes a single checked rest or posed mesh for surface queries.
 */

#ifndef TS_RIG_TRANSFER_SURFACE_H
#define TS_RIG_TRANSFER_SURFACE_H

#include "rig/transfer/projection.h"
#include "rig/transfer/vertex-map.h"
#include "rig/result.h"
#include "base/math/spatial/aabb/box-tree.h"

#include <array>

namespace XOS::TS::Rig::Detail {

/**
 * @brief Triangle acceleration data for a mesh retained by the caller.
 */
class SurfaceIndex final {
public:

    /**
     * @brief Builds a triangle tree and per-vertex normals.
     * @param mesh Validated mesh that outlives the index.
     * @return True when all faces can be triangulated.
     */
    [[nodiscard]] bool Build(const Soup& mesh);

    /**
     * @brief Shoots a ray at the surface.
     * @param origin Starting point.
     * @param direction Ray vector, not necessarily normalized.
     * @param limit Inclusive maximum ray parameter, replaced by the nearest hit.
     * @param skip Optional vertex whose incident faces cannot occlude it.
     * @return Hit triangle or UINT32_MAX for a miss.
     */
    [[nodiscard]] uint32_t Ray(
        const glm::dvec3& origin,
        const glm::dvec3& direction,
        double&           limit,
        uint32_t          skip = UINT32_MAX) const;

    /**
     * @brief Maps every target point to a unique nearest compatible surface location.
     * @param target Destination mesh with generated normals.
     * @param limits Finite tolerances in mesh units.
     * @param map Empty stencil stream filled on success.
     * @return First failed row or maximum distance.
     */
    [[nodiscard]] Result
    Project(const SurfaceIndex& target, const Projection& limits, VertexMap& map) const;

    /**
     * @brief Borrowed logical vertices and owned checked triangle indices.
     */
    std::span<const glm::vec3>           points_;
    std::vector<std::array<uint32_t, 3>> triangles_;

    /**
     * @brief Unit normals for vertex-to-face orientation and heat source tests.
     */
    std::vector<glm::dvec3> normals_;

private:

    /**
     * @brief Distinguishes a competing projection from a triangle boundary on the same sheet.
     * @param point Target rest point.
     * @param face Candidate source triangle.
     * @param hit Closest point on that triangle.
     * @param tolerance Roundoff allowance for identifying shared source features.
     * @return True when no incident triangle admits a closer projection from the shared feature.
     */
    [[nodiscard]] bool IsLocalMinimum(
        const glm::dvec3& point,
        uint32_t          face,
        const glm::dvec3& hit,
        double            tolerance) const;

    /**
     * @brief Bounding boxes indexed in triangle order.
     */
    XOS::TS::Detail::BoxTree tree_;
};

}

#endif
