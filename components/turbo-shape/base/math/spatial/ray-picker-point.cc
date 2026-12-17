/**
 * @file ray-picker-point.cc
 * @brief Ray picker point for geometry primitives.
 */

#include "ray-picker.h"

namespace XOS::TS::Math3D {

/**
 * @brief Tests the picking ray against the supplied geometry.
 * @param point Point in model coordinates.
 * @param distance Distance in model units.
 * @param tolerant Maximum accepted distance in model units.
 * @return True on success, false if the input or operation is invalid.
 */
bool RayPicker::Try(const glm::vec3& point, float* distance, float tolerant) const {
    auto v = point - ray_.Origin();

    if (glm::dot(v, ray_.Dir()) <= 0) {
        return false;
    }

    auto d = glm::length(glm::cross(v, ray_.Dir()));

    if (nullptr != distance) {
        *distance = d;
    }

    return tolerant >= d;
}

}
