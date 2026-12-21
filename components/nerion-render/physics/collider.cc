/**
 * @file collider.cc
 * @brief Validates primitive collision shapes before they are sent to the physics engine.
 */

#include "collider.h"

#include <cmath>
#include <stdexcept>

namespace XOS::Nerion {
namespace {

/**
 * @brief Check a positive, finite shape dimension before Bullet allocates it.
 * @param length Collider dimension to validate, in world units.
 */
void RequireDimension(float length) {
    if (!std::isfinite(length) || length <= 0) {
        throw std::invalid_argument("Collider dimensions must be positive and finite");
    }
}

}  // namespace

/**
 * @brief Create a box using full X, Y, and Z lengths in world units.
 * @param size Full X, Y and Z dimensions in world units.
 * @return Box collider using the supplied full extents.
 */
Collider Collider::Box(Vec3 size) {
    RequireDimension(size.x_);
    RequireDimension(size.y_);
    RequireDimension(size.z_);
    return {Kind::BOX, size};
}

/**
 * @brief Create a sphere using its radius in world units.
 * @param radius Shape radius in world units.
 * @return Sphere collider with the supplied radius.
 */
Collider Collider::Sphere(float radius) {
    RequireDimension(radius);
    return {
        Kind::SPHERE, {radius, 0, 0}
    };
}

/**
 * @brief Create a Y-axis capsule using its radius and the straight section's height.
 * @param radius Shape radius in world units.
 * @param height Straight section height in world units, excluding the cap hemispheres.
 * @return Y-axis capsule collider with the requested radius and straight section height.
 */
Collider Collider::Capsule(float radius, float height) {
    RequireDimension(radius);
    RequireDimension(height);
    return {
        Kind::CAPSULE, {radius, height, 0}
    };
}

}  // namespace XOS::Nerion
