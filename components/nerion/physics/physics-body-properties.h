/**
 * @file physics-body-properties.h
 * @brief Authored collision shape and solver settings for one scene node.
 */

#ifndef NXR_PHYSICS_PHYSICS_BODY_PROPERTIES_H
#define NXR_PHYSICS_PHYSICS_BODY_PROPERTIES_H

#include "collider.h"
#include "rigid-body-options.h"

namespace XOS::Nerion {

/**
 * @brief The configuration saved by Object3D::SetPhysics and consumed by PhysicsWorld.
 */
struct PhysicsBodyProperties {
    /**
     * @brief Authored dimensions are in world units and independent of the node's visual scale.
     */
    Collider collider_;

    /**
     * @brief Motion, mass, contact response, and collision filtering values.
     */
    RigidBodyOptions options_;

    /**
     * @brief Retain the authored shape and material when excluded from scene simulation.
     */
    bool enabled_{true};

    /**
     * @brief Check whether two configurations describe the same body.
     */
    [[nodiscard]] bool operator==(const PhysicsBodyProperties&) const noexcept = default;
};

}  // namespace XOS::Nerion
#endif
