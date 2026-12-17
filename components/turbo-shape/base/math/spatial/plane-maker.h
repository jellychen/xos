/**
 * @file plane-maker.h
 * @brief Plane maker for geometry primitives.
 */

#ifndef TS_BASE_MATH_SPATIAL_PLANE_MAKER_H
#define TS_BASE_MATH_SPATIAL_PLANE_MAKER_H

#include "base/require.h"
#include "ray.h"
#include "plane.h"

namespace XOS::TS::Math3D {

/**
 * @brief Plane maker for geometry.
 */
class PlaneMaker final {
public:

    /**
     * @brief Computes the make result for geometry.
     * @param p0 First point.
     * @param ray Query ray in model coordinates.
     * @return Computed plane.
     */
    static Plane Make(const glm::vec3& p0, const Ray& ray);
};

}

#endif
