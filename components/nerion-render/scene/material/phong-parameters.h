/**
 * @file phong-parameters.h
 * @brief Controls for per-pixel Blinn-Phong shading.
 */

#ifndef NXR_RENDER_SCENE_MATERIAL_PHONG_PARAMETERS_H
#define NXR_RENDER_SCENE_MATERIAL_PHONG_PARAMETERS_H

#include "environment-parameters.h"
#include "lit-parameters.h"

namespace XOS::Nerion {

/**
 * @brief Set the strength and width of highlights on a Phong material.
 */
struct MeshPhongParameters : MeshLitParameters, MeshEnvironmentParameters {
    /**
     * @brief Linear RGB reflectance at normal incidence. Defaults to Three.js color 0x111111.
     */
    Color specular_{0.00560539f, 0.00560539f, 0.00560539f, 1};

    /**
     * @brief Nonnegative highlight exponent. Higher values make a smaller highlight.
     */
    float shininess_{30};

    /**
     * @brief Optional red-channel strength of the punctual specular lobe and environment blend.
     */
    std::shared_ptr<const Texture> specular_map_;

    /**
     * @brief Optional RGB baked irradiance with an independent texture coordinate binding.
     */
    std::shared_ptr<const Texture> light_map_;

    /**
     * @brief Irradiance multiplier. Zero skips the baked texture.
     */
    float light_map_intensity_{1};

    /**
     * @brief Optional red-channel light occlusion. It modulates indirect diffuse lighting.
     */
    std::shared_ptr<const Texture> ao_map_;

    /**
     * @brief Blend between unoccluded light and the authored occlusion, normally in [0, 1].
     */
    float ao_map_intensity_{1};

    /**
     * @brief Optional green-channel opacity map with its own UV transform.
     * @details Set transparent_ on the material to blend the texture's coverage.
     */
    std::shared_ptr<const Texture> alpha_map_;

    /**
     * @brief Use the triangle's world-space normal as the basis for shading.
     */
    bool flat_shaded_{};
};

}  // namespace XOS::Nerion
#endif
