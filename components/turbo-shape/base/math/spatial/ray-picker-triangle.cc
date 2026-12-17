/**
 * @file ray-picker-triangle.cc
 * @brief Ray picker triangle for geometry primitives.
 */

#include "ray-picker.h"

namespace XOS::TS::Math3D {

/**
 * @brief Tests the picking ray against the supplied geometry.
 * @param tri Tri.
 * @param distance Distance in model units.
 * @param point Point in model coordinates.
 * @return True on success, false if the input or operation is invalid.
 */
bool RayPicker::Try(const Triangle& tri, float* distance, glm::vec3* point) const {
    /*
     * Try to pick the point on the triangle that is closest to the ray origin.
     */
    return Try(tri.a_, tri.b_, tri.c_, distance, point);
}

/**
 * @brief Tests the picking ray against the supplied geometry.
 * @param a Vector in the active coordinate frame.
 * @param b Vector in the active coordinate frame.
 * @param c Third operand.
 * @param distance Distance in model units.
 * @param point Point in model coordinates.
 * @return True on success, false if the input or operation is invalid.
 */
bool RayPicker::Try(
    const glm::vec3& a,
    const glm::vec3& b,
    const glm::vec3& c,
    float*           distance,
    glm::vec3*       point) const {
    glm::vec2 baryPosition = {0, 0};
    float     d            = 0;
    if (glm::intersectRayTriangle(ray_.Origin(), ray_.Dir(), a, b, c, baryPosition, d)) {
        if (distance) {
            *distance = d;
        }

        if (point) {
            *point =
                a * baryPosition.x + b * baryPosition.y + (1 - baryPosition.x - baryPosition.y) * c;
        }

        return true;
    }

    return false;
}

}
