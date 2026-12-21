/**
 * @file environment-lobe.h
 * @brief Directional energy retained from a static HDR panorama for shadowing.
 */

#ifndef NXR_RENDER_SCENE_IBL_ENVIRONMENT_LOBE_H
#define NXR_RENDER_SCENE_IBL_ENVIRONMENT_LOBE_H

#include <glm/vec3.hpp>

namespace XOS::Nerion::Detail {

/**
 * @brief Represent a compact source already included in the prefiltered atlas.
 * @details Rotate the centroid with the environment before fitting its shadow camera.
 */
struct EnvironmentLobe {
    /**
     * @brief Unit vector toward the source in the unrotated panorama.
     */
    glm::vec3 direction_{};

    /**
     * @brief RGB radiance integrated over the source solid angle, divided by pi.
     */
    glm::vec3 energy_{};

    /**
     * @brief Angular radius in radians of a disk with the same second moment.
     */
    float radius_{};

    /**
     * @brief Mean radiance outside all detected cones, used to bound subtraction error.
     */
    glm::vec3 fill_{};
};

}  // namespace XOS::Nerion::Detail
#endif
