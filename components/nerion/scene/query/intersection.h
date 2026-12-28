/**
 * @file intersection.h
 * @brief Data returned by a ray query against visual scene geometry.
 */

#ifndef NXR_SCENE_QUERY_INTERSECTION_H
#define NXR_SCENE_QUERY_INTERSECTION_H

#include "../../core/vec2.h"
#include "../../core/vec3.h"
#include "../../renderable/control-handle.h"

#include <cstddef>
#include <memory>
#include <optional>

namespace XOS::Nerion {

class Object3D;

/**
 * @brief One visual scene hit, ordered by increasing distance from the ray origin.
 */
struct RayIntersection {
    /**
     * @brief Distance along the normalized world ray.
     */
    double distance_{};

    /**
     * @brief Hit position in world space.
     */
    Vec3 point_;

    /**
     * @brief Node addressed by the query. For a borrowed standalone root it remains borrowed.
     */
    const Object3D* object_{};

    /**
     * @brief Retains a hit reached through an owning scene link or an owning query argument.
     */
    std::shared_ptr<const Object3D> object_owner_;

    /**
     * @brief Interpolated primary and optional secondary texture coordinates of a mesh hit.
     */
    std::optional<Vec2> uv_;
    std::optional<Vec2> uv1_;

    /**
     * @brief Surface normal in world space, facing against the query ray.
     */
    std::optional<Vec3> normal_;

    /**
     * @brief Weights of the three triangle vertices in their authored order.
     */
    std::optional<Vec3> barycentric_;

    /**
     * @brief Triangle number in the authored stream for a mesh hit.
     */
    std::optional<std::size_t> face_index_;

    /**
     * @brief Instance slot for an InstancedMesh, or source element for a line or point hit.
     */
    std::optional<std::size_t> instance_id_;
    /**
     * @brief Public BatchedMesh instance ID, independent of internal draw ordering.
     */
    std::optional<std::size_t> batch_id_;

    /**
     * @brief Source element of a line or point hit.
     */
    std::optional<std::size_t> index_;

    /**
     * @brief Shortest world distance from the ray to the line or point picked.
     */
    std::optional<double> distance_to_ray_;

    /**
     * @brief Manipulator operation at this hit. NONE for ordinary scene primitives.
     */
    ControlHandle control_handle_{};
};

}  // namespace XOS::Nerion
#endif
