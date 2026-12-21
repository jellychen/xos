/**
 * @file plane.h
 * @brief Infinite plane defined by a direction and signed offset.
 */

#ifndef NXR_RENDER_CORE_SPATIAL_PLANE_H
#define NXR_RENDER_CORE_SPATIAL_PLANE_H

#include "../vec3.h"

namespace XOS::Nerion {

/**
 * @brief The normalized plane equation dot(normal, point) + constant = 0.
 */
class Plane final {
public:

    /**
     * @brief Start with the YZ plane facing local positive X.
     */
    Plane() noexcept = default;

    /**
     * @brief Create a normalized plane equation from the supplied coefficients.
     * @param normal Finite nonzero normal.
     * @param constant Constant in the equation before normalization.
     */
    Plane(Vec3 normal, double constant);

    /**
     * @brief Replace the equation with one passing through a point.
     * @param normal Finite nonzero normal.
     * @param point Point on the plane in the same coordinate space.
     */
    void SetFromNormalAndCoplanarPoint(Vec3 normal, Vec3 point);

    /**
     * @brief Return the signed distance from the plane to a point.
     * @param point Coordinate to project onto the normal direction.
     * @return Distance signed along the normal.
     */
    [[nodiscard]] double DistanceToPoint(Vec3 point) const noexcept;

    /**
     * @brief Read the normalized plane equation.
     */
    [[nodiscard]] Vec3 Normal() const noexcept {
        return normal_;
    }

    [[nodiscard]] double Constant() const noexcept {
        return constant_;
    }

private:

    /**
     * @brief Unit orientation and corresponding constant in world units.
     */
    Vec3   normal_{1, 0, 0};
    double constant_{};
};

}  // namespace XOS::Nerion
#endif
