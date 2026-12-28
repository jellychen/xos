/**
 * @file collider.h
 * @brief Backend-independent rigid-body collision shape descriptions.
 */

#ifndef NXR_PHYSICS_COLLIDER_H
#define NXR_PHYSICS_COLLIDER_H

#include "../core/vec3.h"

namespace XOS::Nerion {

/**
 * @brief Describe a primitive shape centered on the body's local origin.
 */
class Collider final {
public:

    /**
     * @brief Primitive geometry supported by PhysicsWorld.
     */
    enum class Kind {
        BOX,
        SPHERE,
        CAPSULE,
        AUTO_BOX
    };

    /**
     * @brief Fit a box to this node's own geometry when attaching it to the solver.
     * @return Automatic box description. Geometry-free nodes use a centered unit cube.
     */
    [[nodiscard]] static Collider AutoBox() noexcept {
        return {Kind::AUTO_BOX, {}};
    }

    /**
     * @brief Create a box using full X, Y, and Z lengths in world units.
     */
    [[nodiscard]] static Collider Box(Vec3 size);

    /**
     * @brief Create a sphere using its radius in world units.
     */
    [[nodiscard]] static Collider Sphere(float radius);

    /**
     * @brief Create a Y-axis capsule using its radius and the straight section's height.
     */
    [[nodiscard]] static Collider Capsule(float radius, float height);

    /**
     * @brief Return the stored collision primitive.
     */
    [[nodiscard]] Kind Shape() const noexcept {
        return kind_;
    }

    /**
     * @brief Return the box lengths, sphere radius in X, or capsule radius and height in X/Y.
     */
    [[nodiscard]] Vec3 Dimensions() const noexcept {
        return dimensions_;
    }

    /**
     * @brief Compare the exact authored dimensions and primitive.
     */
    [[nodiscard]] bool operator==(const Collider& other) const noexcept {
        return kind_ == other.kind_ && dimensions_.x_ == other.dimensions_.x_ &&
               dimensions_.y_ == other.dimensions_.y_ && dimensions_.z_ == other.dimensions_.z_;
    }

private:

    /**
     * @brief Store dimensions already validated by the shape factories.
     */
    Collider(Kind kind, Vec3 dimensions) noexcept : kind_(kind), dimensions_(dimensions) {
    }

    /**
     * @brief Primitive type retained for scene-to-Jolt conversion.
     */
    Kind kind_;

    /**
     * @brief Authored dimensions independent of the visual node's scale.
     */
    Vec3 dimensions_;
};

}  // namespace XOS::Nerion
#endif
