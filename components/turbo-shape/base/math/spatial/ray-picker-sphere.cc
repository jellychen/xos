/**
 * @file ray-picker-sphere.cc
 * @brief Ray picker sphere for geometry primitives.
 */

#include "ray-picker.h"

namespace XOS::TS::Math3D {

/**
 * @brief Tests the picking ray against the supplied geometry.
 * @param center Center in model coordinates.
 * @param radius Radius in model units.
 * @param distance Distance in model units.
 * @param position Position in model coordinates.
 * @param normal Normal direction in model space.
 * @return True on success, false if the input or operation is invalid.
 */
bool RayPicker::Try(
    const glm::vec3& center,
    float            radius,
    float*           distance,
    glm::vec3*       position,
    glm::vec3*       normal) const {
    glm::vec3 intersectionPosition = {0, 0, 0};
    glm::vec3 intersectionNormal   = {0, 0, 0};
    if (!glm::intersectRaySphere(
            ray_.Origin(), ray_.Dir(), center, radius, intersectionPosition, intersectionNormal)) {
        return false;
    }

    if (normal) {
        *normal = intersectionNormal;
    }

    if (distance) {
        *distance = glm::distance(intersectionPosition, ray_.Origin());
    }

    if (position) {
        *position = intersectionPosition;
    }

    return true;
}

}
