/**
 * @file plane-maker.cc
 * @brief Plane maker for geometry primitives.
 */

#include "plane-maker.h"

namespace XOS::TS::Math3D {

/**
 * @brief Computes the make result for geometry.
 * @param p0 First point.
 * @param ray Query ray in model coordinates.
 * @return Computed plane.
 */
Plane PlaneMaker::Make(const glm::vec3& p0, const Ray& ray) {
    return Plane(p0, ray.GetPoint(0), ray.GetPoint(1));
}

}
