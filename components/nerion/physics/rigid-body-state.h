/**
 * @file rigid-body-state.h
 * @brief Internal Jolt ownership shared by the body and its simulation world.
 */

#ifndef NXR_PHYSICS_RIGID_BODY_STATE_H
#define NXR_PHYSICS_RIGID_BODY_STATE_H

#include "rigid-body-options.h"
#include "../scene/object-3d.h"

#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyInterface.h>
#include <glm/mat3x3.hpp>

namespace XOS::Nerion::Detail {

/**
 * @brief Bridge an independent public handle to a world-owned Jolt body.
 */
struct RigidBodyState {
    /**
     * @brief Visual node retained even if the application lets go of its reference.
     */
    std::shared_ptr<Object3D> node_;

    /**
     * @brief Captured configuration, including native filtering and scene synchronization.
     */
    PhysicsBodyProperties properties_;

    /**
     * @brief Whether this body follows membership and properties from PhysicsWorld::SyncScene.
     */
    bool scene_managed_{};

    /**
     * @brief Scale and shear in the body's original rigid coordinate frame.
     */
    glm::mat3 visual_stretch_{1};

    /**
     * @brief Preserve explicitly authored visual matrices during physics updates.
     */
    bool matrix_authored_{};

    /**
     * @brief Creation data exists only until the prepared body is registered.
     */
    std::unique_ptr<JPH::BodyCreationSettings> pending_;

    /**
     * @brief Borrow the world's interface while the registered ID is valid.
     */
    JPH::BodyInterface* bodies_{};
    JPH::BodyID         id_{};

    /**
     * @brief Read-only snapshots retained after removing the solver body.
     */
    Vec3 position_{};
    Vec3 velocity_{};
};

/**
 * @brief Convert an NXR vector to Jolt after checking its coordinates.
 */
[[nodiscard]] JPH::Vec3 ToJolt(Vec3 value);

/**
 * @brief Copy a Jolt vector into an NXR public vector.
 */
[[nodiscard]] Vec3 FromJolt(const JPH::Vec3& value) noexcept;

}  // namespace XOS::Nerion::Detail
#endif
