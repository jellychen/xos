/**
 * @file bed-placement.h
 * @brief Share the Z-up print bed reference between the viewport and mesh export.
 */
#ifndef APP_SR3D_MODEL_BED_PLACEMENT_H
#define APP_SR3D_MODEL_BED_PLACEMENT_H

#include <glm/vec3.hpp>
#include <numeric>

namespace XOS::Sr3d::Detail {

/**
 * @brief Determine the bottom center of the entire assembly without overflowing a sum.
 * @param low Minimum world coordinates.
 * @param high Maximum world coordinates.
 * @return Point to subtract from the assembly to place it at the bed origin.
 */
[[nodiscard]] inline glm::vec3 BedOrigin(glm::vec3 low, glm::vec3 high) noexcept {
    return {std::midpoint(low.x, high.x), std::midpoint(low.y, high.y), low.z};
}

}
#endif
