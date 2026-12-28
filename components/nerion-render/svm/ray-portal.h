/**
 * @file ray-portal.h
 * @brief Retain world-space factors for an immutable Ray Portal BSDF.
 */

#ifndef NXR_RENDER_SVM_RAY_PORTAL_H
#define NXR_RENDER_SVM_RAY_PORTAL_H

#include <glm/vec3.hpp>

#include <optional>

namespace XOS::Nerion::Detail {

/**
 * @brief Free-standing portal parameters shared by copies of the compiled material.
 * @details Runtime vector expressions use unit factors here. Their signed
 * XYZ components occupy the two otherwise unused scalar response slots.
 */
struct RayPortal {
    /**
     * @brief World position in scene units. Empty selects the actual hit position.
     */
    std::optional<glm::vec3> position_;

    /**
     * @brief World direction before normalization. Zero preserves the current direction.
     */
    glm::vec3 direction_{};
};

}

#endif
