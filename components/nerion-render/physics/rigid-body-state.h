/**
 * @file rigid-body-state.h
 * @brief Internal Bullet ownership shared by the body and its simulation world.
 */

#ifndef NXR_RENDER_PHYSICS_RIGID_BODY_STATE_H
#define NXR_RENDER_PHYSICS_RIGID_BODY_STATE_H

#include "rigid-body-options.h"
#include "../scene/object-3d.h"

#include <btBulletDynamicsCommon.h>
#include <glm/mat3x3.hpp>

namespace XOS::Nerion::Detail {

/**
 * @brief Keep the Bullet shape and motion state alive longer than the native body.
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
     * @brief Whether the native body is attached to an owning world.
     */
    bool attached_{};

    /**
     * @brief Geometry read by collision queries and contact generation.
     */
    std::unique_ptr<btCollisionShape> shape_;

    /**
     * @brief Pose supplied to Bullet when the body is driven by the scene.
     */
    std::unique_ptr<btDefaultMotionState> motion_state_;

    /**
     * @brief Native solver body borrowing shape and motionState.
     */
    std::unique_ptr<btRigidBody> native_;
};

/**
 * @brief Convert an NXR vector to Bullet after checking its coordinates.
 */
[[nodiscard]] btVector3 ToBullet(Vec3 value);

/**
 * @brief Copy a Bullet vector into an NXR public vector.
 */
[[nodiscard]] Vec3 FromBullet(const btVector3& value) noexcept;

}  // namespace XOS::Nerion::Detail
#endif
