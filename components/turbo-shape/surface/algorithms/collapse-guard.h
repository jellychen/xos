/**
 * @file collapse-guard.h
 * @brief Maintains the live triangle set during endpoint-only simplification.
 */

#ifndef TS_SURFACE_ALGORITHMS_COLLAPSE_GUARD_H
#define TS_SURFACE_ALGORITHMS_COLLAPSE_GUARD_H

#include "contact-query.h"
#include "base/math/spatial/aabb/tree.h"

namespace XOS::TS::Surface::Detail {

/**
 * @brief Checks proposed one-rings against each other and the unchanged part of a triangle mesh.
 * @details Positions are immutable. Face handles remain stable until garbage collection.
 */
class CollapseGuard {
public:

    /**
     * @brief Builds an index over the initial triangle faces.
     * @param mesh Valid triangulated surface.
     */
    explicit CollapseGuard(const Mesh& mesh);

    /**
     * @brief Commits the spatial update only for a valid replacement fan.
     * @param mesh Mesh before the pending collapse.
     * @param edge Oriented edge whose tail is about to be removed.
     * @return True if the caller must immediately perform this collapse.
     */
    [[nodiscard]] bool Accept(const Mesh& mesh, Halfedge edge);

private:

    /**
     * @brief Calculates enclosing bounds from the original endpoint positions.
     * @param triangle Three indexed corners.
     * @return Box used for both insertion and overlap queries.
     */
    [[nodiscard]] Math3D::AABB::Box BoundsOf(const ContactTriangle& triangle) const;

    /**
     * @brief Finds overlaps outside the fan being replaced.
     * @param triangle Proposed triangle in the new fan.
     * @param removed Index shared by all obsolete triangles.
     * @return True if an unrelated contact would be introduced.
     */
    [[nodiscard]] bool Intersects(const ContactTriangle& triangle, Vertex removed);

    /**
     * @brief Persistent triangle data and leaf handles indexed by original face slot.
     */
    Math3D::AABB::Tree           tree_;
    std::vector<glm::dvec3>      positions_;
    std::vector<ContactTriangle> triangles_;
    std::vector<int32_t>         leaves_;

    /**
     * @brief Reusable storage for a pending fan and depth-first queries.
     */
    std::vector<ContactTriangle>               pending_;
    std::vector<const Math3D::AABB::TreeNode*> stack_;
};

}
#endif
