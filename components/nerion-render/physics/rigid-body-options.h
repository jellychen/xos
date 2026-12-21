/**
 * @file rigid-body-options.h
 * @brief Motion and contact settings for an NXR rigid body.
 */

#ifndef NXR_RENDER_PHYSICS_RIGID_BODY_OPTIONS_H
#define NXR_RENDER_PHYSICS_RIGID_BODY_OPTIONS_H

#include <cstdint>

namespace XOS::Nerion {

/**
 * @brief Configure the object's motion and collision response when adding it to a world.
 */
struct RigidBodyOptions {
    /**
     * @brief Which side of the Scene–physics boundary drives the body's transform.
     */
    enum class Motion {
        /**
         * @brief Hold the pose captured when the body is added or synchronized.
         */
        STATIC,

        /**
         * @brief Apply gravity, impulses and contact constraints, then update the node.
         */
        DYNAMIC,

        /**
         * @brief Use the node's authored pose before each simulation step.
         */
        KINEMATIC
    };

    /**
     * @brief Direction of transform synchronization.
     */
    Motion motion_{Motion::DYNAMIC};

    /**
     * @brief Dynamic mass in kilograms. Static and kinematic bodies have infinite solver mass.
     */
    float mass_{1};

    /**
     * @brief Coefficient of sliding friction.
     */
    float friction_{0.5f};

    /**
     * @brief Coefficient of restitution in [0, 1].
     */
    float restitution_{};

    /**
     * @brief Bits this collider belongs to.
     */
    std::uint16_t collision_group_{1};

    /**
     * @brief Groups this collider can interact with.
     */
    std::uint16_t collision_mask_{0xffff};

    /**
     * @brief Fractional damping of linear velocity in [0, 1].
     */
    float linear_damping_{};

    /**
     * @brief Fractional damping of angular velocity in [0, 1].
     */
    float angular_damping_{};

    /**
     * @brief Enable continuous collision detection above this travel per fixed step, in world
     * units. Zero disables the sweep.
     */
    float ccd_motion_threshold_{};

    /**
     * @brief World-space radius of the CCD sphere, sized to fit within the collider.
     */
    float ccd_swept_sphere_radius_{};

    /**
     * @brief Throw std::invalid_argument if these values cannot configure a body.
     */
    void Validate() const;

    /**
     * @brief Compare authored settings before reconfiguring a registered body.
     */
    [[nodiscard]] bool operator==(const RigidBodyOptions&) const noexcept = default;
};

}  // namespace XOS::Nerion
#endif
