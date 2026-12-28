/** @file bevel-axis.h
 * @brief Camera-plane proxy for a bidirectional mesh bevel grip.
 */
#pragma once

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <cmath>

namespace XOS::Sr3d::Detail {

/** @brief Preserve the projected normal at the actual pivot, even off the optical axis.
 * Moving along the eye ray does not change the projection. Remove just enough of
 * it to place the handle in the camera plane, keeping its length and drag gain.
 */
inline glm::vec3 BevelAxis(glm::vec3 axis, glm::vec3 ray, glm::vec3 forward, glm::vec3 up) {
    const float depth = glm::dot(ray, forward);
    const float scale = glm::length(axis);
    if (std::abs(depth) > 1e-6f) {
        const auto screen = axis - ray * (glm::dot(axis, forward) / depth);
        const auto length = glm::length(screen);
        if (length > 1e-5f * scale) {
            return screen * (scale / length);
        }
    }
    return up * scale;
}
}
