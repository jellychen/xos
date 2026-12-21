/**
 * @file sphere.h
 * @brief Spherical bounds for lightweight spatial queries.
 */

#ifndef NXR_RENDER_CORE_SPATIAL_SPHERE_H
#define NXR_RENDER_CORE_SPATIAL_SPHERE_H

#include "../vec3.h"

namespace XOS::Nerion {

/**
 * @brief A center and radius in one coordinate space.
 */
struct Sphere {
    /**
     * @brief Sphere center in scene units.
     */
    Vec3 center_;

    /**
     * @brief Radius. A negative value represents an empty sphere.
     */
    double radius_{-1};

    /**
     * @brief Check whether the sphere's radius defines a valid nonempty bound.
     * @return True for a negative, nonfinite or unordered radius.
     */
    [[nodiscard]] bool IsEmpty() const noexcept;

    /**
     * @brief Check whether a point is at or within the sphere's surface.
     * @param point Point in the same coordinate space.
     * @return True for interior and boundary points.
     */
    [[nodiscard]] bool ContainsPoint(Vec3 point) const noexcept;
};

}  // namespace XOS::Nerion
#endif
