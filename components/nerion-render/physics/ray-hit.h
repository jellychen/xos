/**
 * @file ray-hit.h
 * @brief Result of a closest-hit query against the physics world.
 */

#ifndef NXR_RENDER_PHYSICS_RAY_HIT_H
#define NXR_RENDER_PHYSICS_RAY_HIT_H

#include "../core/vec3.h"

#include <memory>

namespace XOS::Nerion {

class RigidBody;

/**
 * @brief Record a hit along the requested ray segment in world coordinates.
 */
struct RayHit {
    /**
     * @brief Body hit by the query.
     */
    std::shared_ptr<RigidBody> body_;

    /**
     * @brief Intersection position.
     */
    Vec3 position_;

    /**
     * @brief Unit surface normal pointing out of the collider.
     */
    Vec3 normal_;

    /**
     * @brief Segment fraction from the ray origin to the hit, in [0, 1].
     */
    float fraction_;
};

}  // namespace XOS::Nerion
#endif
