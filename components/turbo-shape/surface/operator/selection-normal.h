/**
 * @file selection-normal.h
 * @brief Handles opposing and empty sets of surface normals.
 */

#ifndef TS_SURFACE_OPERATOR_SELECTION_NORMAL_H
#define TS_SURFACE_OPERATOR_SELECTION_NORMAL_H

#include <cmath>

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

namespace XOS::TS::Surface::Detail {

/**
 * @brief Normalizes a direction only when it has a finite, nonzero magnitude.
 * @param sum Accumulated normals in a common coordinate system.
 * @return Unit vector, or zero when the selection has no unique direction.
 */
[[nodiscard]] inline glm::vec3 SelectionNormal(glm::vec3 sum) noexcept {
    const auto squared = glm::dot(sum, sum);
    return squared > 0 && std::isfinite(squared) ? glm::normalize(sum) : glm::vec3(0);
}

}

#endif
