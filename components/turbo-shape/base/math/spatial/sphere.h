/**
 * @file sphere.h
 * @brief Sphere for geometry primitives.
 */

#ifndef TS_BASE_MATH_SPATIAL_SPHERE_H
#define TS_BASE_MATH_SPATIAL_SPHERE_H

#include "base/require.h"
#include "base/math/vector.h"
#include "aabb/box.h"

namespace XOS::TS::Math3D {

/**
 * @brief Sphere for geometry.
 */
class Sphere final {
public:

    /**
     * @brief Initializes the sphere with its default state.
     */
    Sphere() = default;

    /**
     * @brief Initializes the sphere from the supplied parameters.
     * @param center Center in model coordinates.
     * @param radius Radius in model units.
     */
    Sphere(const glm::vec3& center, float radius);

    /**
     * @brief Computes the center of the geometry.
     * @return Borrowed center reference, valid while the underlying storage is unchanged.
     */
    const glm::vec3& Center() const;

    /**
     * @brief Retrieves the radius of the sphere.
     * @return Radius.
     */
    float Radius() const;

    /**
     * @brief Restores the initial state.
     * @param center Center in model coordinates.
     * @param radius Radius in model units.
     */
    void Reset(const glm::vec3& center, float radius);

    /**
     * @brief Computes the intersection for the supplied geometry.
     * @param sphere Sphere.
     * @return True if an intersection was found.
     */
    bool Intersect(const Sphere& sphere) const;

    /**
     * @brief Computes the intersection for the supplied geometry.
     * @param box Axis-aligned bounds.
     * @return True if an intersection was found.
     */
    bool Intersect(const XOS::TS::Math3D::AABB::Box& box) const;

private:

    /**
     * @brief Center.
     */
    glm::vec3 center_ = {0, 0, 0};

    /**
     * @brief Radius in model units.
     */
    float radius_ = 0;
};

}

#endif
