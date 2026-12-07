/**
 * @file rigid-body.h
 * @brief Application-facing rigid body handle with private Bullet storage.
 */

#ifndef NXR_PHYSICS_RIGID_BODY_H
#define NXR_PHYSICS_RIGID_BODY_H

#include "../core/vec3.h"

#include <memory>

namespace XOS::Nerion {

class Object3D;
class PhysicsWorld;

namespace Detail {
struct RigidBodyState;
}

/**
 * @brief Access a body's kinematics without exposing Bullet types.
 */
class RigidBody final {
public:

    /**
     * @brief Destroy the type-erased collision shape and native body after it is detached.
     */
    ~RigidBody();

    /**
     * @brief Disallows duplicating ownership of the native collision object and its registration.
     */
    RigidBody(const RigidBody&) = delete;

    /**
     * @brief Disallows replacing the native collision object and its registration by copy.
     */
    RigidBody& operator=(const RigidBody&) = delete;

    /**
     * @brief Borrow the scene node associated with the body.
     */
    [[nodiscard]] const std::shared_ptr<Object3D>& Node() const noexcept;

    /**
     * @brief Query the simulated center position in world units.
     */
    [[nodiscard]] Vec3 Position() const noexcept;

    /**
     * @brief Query the linear velocity in world units per second.
     */
    [[nodiscard]] Vec3 LinearVelocity() const noexcept;

    /**
     * @brief Set the world-space velocity of an attached dynamic body and wake it.
     */
    void SetLinearVelocity(Vec3 velocity);

    /**
     * @brief Apply a world-space impulse at the body's center and wake it.
     */
    void ApplyImpulse(Vec3 impulse);

private:

    friend class PhysicsWorld;

    /**
     * @brief Accept fully initialized native state from PhysicsWorld.
     */
    explicit RigidBody(std::unique_ptr<Detail::RigidBodyState> state);

    /**
     * @brief Opaque native state owned with this handle.
     */
    std::unique_ptr<Detail::RigidBodyState> state_;
};

}  // namespace XOS::Nerion
#endif
