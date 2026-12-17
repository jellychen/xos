/**
 * @file intersect.cc
 * @brief Intersect for geometry primitives.
 */

#include "intersect.h"

#include "ray.h"
#include "triangle.h"

namespace XOS::TS::Math3D {

/**
 * @brief Tests the ray against the triangle and computes the hit parameters.
 * @param ray Query ray in model coordinates.
 * @param tri Tri.
 * @param point Point in model coordinates.
 * @return True if an intersection was found.
 */
bool Intersect::RayTriangle(const Ray& ray, float tri[9], glm::vec3* point) {
    assert(tri);

    return RayTriangle(
        ray,
        glm::vec3(tri[0], tri[1], tri[2]),
        glm::vec3(tri[3], tri[4], tri[5]),
        glm::vec3(tri[6], tri[7], tri[8]),
        point);
}

/**
 * @brief Tests the ray against the triangle and computes the hit parameters.
 * @param ray Query ray in model coordinates.
 * @param a Vector in the active coordinate frame.
 * @param b Vector in the active coordinate frame.
 * @param c Third operand.
 * @param point Point in model coordinates.
 * @return True if an intersection was found.
 */
bool Intersect::RayTriangle(
    const Ray&       ray,
    const glm::vec3& a,
    const glm::vec3& b,
    const glm::vec3& c,
    glm::vec3*       point) {
    glm::vec3 origin = ray.Origin();
    glm::vec3 dir    = ray.Dir();

    glm::vec2 baryPosition = {0, 0};
    float     d            = 0;
    if (glm::intersectRayTriangle(origin, dir, a, b, c, baryPosition, d)) {
        if (nullptr != point) {
            *point =
                a * baryPosition.x + b * baryPosition.y + c * (1 - baryPosition.x - baryPosition.y);
        }

        return true;
    }

    return false;
}

/**
 * @brief Tests the ray against the triangle and computes the hit parameters.
 * @param ray Query ray in model coordinates.
 * @param triangle Triangle under consideration.
 * @param point Point in model coordinates.
 * @return True if an intersection was found.
 */
bool Intersect::RayTriangle(const Ray& ray, const Triangle& triangle, glm::vec3* point) {
    return RayTriangle(ray, triangle.a_, triangle.b_, triangle.c_, point);
}

}
