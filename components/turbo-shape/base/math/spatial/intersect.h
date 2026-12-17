/**
 * @file intersect.h
 * @brief Intersect for geometry primitives.
 */

#ifndef TS_BASE_MATH_SPATIAL_INTERSECT_H
#define TS_BASE_MATH_SPATIAL_INTERSECT_H

#include "base/require.h"
#include "base/math/vector.h"
#include "base/math/matrix.h"

namespace XOS::TS::Math3D {

class Ray;

class Triangle;

/**
 * @brief Intersect for geometry.
 */
class Intersect final {
public:

    /**
     * @brief Tests the ray against the triangle and computes the hit parameters.
     * @param ray Query ray in model coordinates.
     * @param tri Tri.
     * @param point Point in model coordinates or null when omitted.
     * @return True if an intersection was found.
     */
    static bool RayTriangle(const Ray& ray, float tri[9], glm::vec3* point = nullptr);

    /**
     * @brief Tests the ray against the triangle and computes the hit parameters.
     * @param ray Query ray in model coordinates.
     * @param a Vector in the active coordinate frame.
     * @param b Vector in the active coordinate frame.
     * @param c Third operand.
     * @param point Point in model coordinates or null when omitted.
     * @return True if an intersection was found.
     */
    static bool RayTriangle(
        const Ray&       ray,
        const glm::vec3& a,
        const glm::vec3& b,
        const glm::vec3& c,
        glm::vec3*       point = nullptr);

    /**
     * @brief Tests the ray against the triangle and computes the hit parameters.
     * @param ray Query ray in model coordinates.
     * @param triangle Triangle under consideration.
     * @param point Point in model coordinates or null when omitted.
     * @return True if an intersection was found.
     */
    static bool RayTriangle(const Ray& ray, const Triangle& triangle, glm::vec3* point = nullptr);
};

}

#endif
