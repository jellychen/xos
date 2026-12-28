/**
 * @file bvh-query.h
 * @brief Keep a resumable stackless query in per-lane graph state.
 */

#ifndef PARALLIX_CORE_NODES_BVH_QUERY_H
#define PARALLIX_CORE_NODES_BVH_QUERY_H

#include "vector.h"

#include <optional>

namespace XOS::Parallix {

/**
 * @brief Capture an immutable predicate and one shared mutable cursor.
 * Copying the handle continues the same traversal.
 */
struct BvhQuery {
    /**
     * @brief Select the intersection test while recording the kernel.
     */
    enum class Kind {
        /**
         * @brief Inclusive box overlap.
         */
        AABB,

        /**
         * @brief Half-line clipped against each node.
         */
        RAY,

        /**
         * @brief Sweep against radius-inflated boxes.
         */
        CAPSULE,

        /**
         * @brief Exact squared distance to each box.
         */
        SPHERE,

        /**
         * @brief Restrict box matches to embedded triangles.
         */
        MESH_AABB,

        /**
         * @brief Test the closest point on each candidate triangle.
         */
        MESH_SPHERE,
    };

    /**
     * @brief Host-side specialization, absent from the device program.
     */
    Kind kind_;

    /**
     * @brief Packed hierarchy binding.
     */
    Value table_;

    /**
     * @brief First corner, ray origin or sphere center.
     */
    Vector3 origin_;

    /**
     * @brief Second corner or reciprocal ray displacement with zero for parallel axes.
     */
    Vector3 direction_;

    /**
     * @brief Nonnegative radius for capsules or squared radius for spheres.
     */
    Value extent_;

    /**
     * @brief Position block address for mesh queries.
     */
    Value payload_;

    /**
     * @brief Validated number of embedded triangles for mesh queries.
     */
    Value faces_;

    /**
     * @brief First unvisited node in preorder.
     */
    Value cursor_;

    /**
     * @brief Exclusive end of the selected subtree.
     */
    Value limit_;

    /**
     * @brief Recording-local alternatives for a runtime choice of test or tree.
     * An empty handle keeps the ordinary statically specialized walk.
     */
    std::optional<Value> choice_ = std::nullopt;
};

/**
 * @brief Snapshot one of two spatial cursors at the current lane position.
 * @param condition Boolean node evaluated before either cursor advances again.
 * @param yes Query used on true lanes.
 * @param no Alternate query in the same family, either both BVH or both mesh.
 * @return Independent traversal starting at the selected cursor's next node.
 * @throws std::logic_error For mixed families, invalid scopes or non-boolean conditions.
 */
[[nodiscard]] BvhQuery Select(Value condition, const BvhQuery& yes, const BvhQuery& no);

}  // namespace XOS::Parallix

#endif
