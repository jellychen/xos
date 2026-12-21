/**
 * @file ray.h
 * @brief Normalized half-line and its lightweight geometric intersections.
 */

#ifndef NXR_RENDER_CORE_SPATIAL_RAY_H
#define NXR_RENDER_CORE_SPATIAL_RAY_H

#include "box-3.h"
#include "plane.h"
#include "sphere.h"

#include <optional>

namespace XOS::Nerion {

/**
 * @brief World-space ray used by the scene Raycaster and standalone math queries.
 */
class Ray final {
public:

    /**
     * @brief Start with a ray at the origin extending along negative Z.
     */
    Ray() noexcept = default;

    /**
     * @brief Construct and normalize a ray.
     * @param origin Finite starting point.
     * @param direction Finite nonzero direction.
     */
    Ray(Vec3 origin, Vec3 direction) {
        Set(origin, direction);
    }

    /**
     * @brief Replace the origin and normalize the supplied direction.
     * @param origin Finite starting point.
     * @param direction Finite nonzero direction.
     */
    void Set(Vec3 origin, Vec3 direction);

    /**
     * @brief Evaluate a world coordinate along the ray.
     * @param distance Signed distance in the normalized direction.
     * @return Corresponding point.
     */
    [[nodiscard]] Vec3 At(double distance) const noexcept;

    /**
     * @brief Project a point onto the positive half-line or its origin.
     * @param point Candidate point in the same coordinate space.
     * @return Closest coordinate on the ray.
     */
    [[nodiscard]] Vec3 ClosestPointToPoint(Vec3 point) const noexcept;

    /**
     * @brief Find distance to the closest point on the ray.
     * @param point Candidate point.
     * @return Nonnegative distance.
     */
    [[nodiscard]] double DistanceToPoint(Vec3 point) const noexcept;

    /**
     * @brief Return the first forward crossing of a box's boundary.
     * @param box Bounds in the ray's coordinate space.
     * @return Crossing position, or an empty result.
     */
    [[nodiscard]] std::optional<Vec3> IntersectBox(const Box3& box) const noexcept;

    /**
     * @brief Return the first forward crossing of a sphere's surface.
     * @param sphere Spherical bound in the ray's coordinate space.
     * @return Crossing position, or an empty result.
     */
    [[nodiscard]] std::optional<Vec3> IntersectSphere(const Sphere& sphere) const noexcept;

    /**
     * @brief Return the point where the ray reaches a plane.
     * @param plane Infinite plane in the ray's coordinate space.
     * @return Crossing position, origin for a coplanar ray, or an empty result.
     */
    [[nodiscard]] std::optional<Vec3> IntersectPlane(const Plane& plane) const noexcept;

    /**
     * @brief Read the origin and normalized direction of this ray.
     */
    [[nodiscard]] Vec3 Origin() const noexcept {
        return origin_;
    }

    [[nodiscard]] Vec3 Direction() const noexcept {
        return direction_;
    }

private:

    /**
     * @brief Ray origin and unit direction in the same coordinate space.
     */
    Vec3 origin_;
    Vec3 direction_{0, 0, -1};
};

}  // namespace XOS::Nerion
#endif
