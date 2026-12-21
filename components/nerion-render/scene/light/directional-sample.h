/**
 * @file directional-sample.h
 * @brief One directional source in a progressive irradiance update.
 */
#ifndef NXR_RENDER_SCENE_DIRECTIONAL_SAMPLE_H
#define NXR_RENDER_SCENE_DIRECTIONAL_SAMPLE_H

#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>

namespace XOS::Nerion {

/**
 * @brief Supply an orthographic projection including the [0,1] texture bias.
 */
struct DirectionalSample {
    /**
     * @brief Direction toward the light, in world space.
     */
    glm::vec3 direction_{0, 1, 0};

    /**
     * @brief Linear RGB irradiance for a perpendicular surface.
     */
    glm::vec3 energy_{1};

    /**
     * @brief Map world positions to normalized shadow UV and increasing depth.
     */
    glm::mat4 projection_{1};

    /**
     * @brief Shadow resolution. Zero disables shadow casting for this sample.
     */
    unsigned resolution_{512};
};

}
#endif
