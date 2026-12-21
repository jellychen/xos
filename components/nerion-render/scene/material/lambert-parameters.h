/**
 * @file lambert-parameters.h
 * @brief Controls for the diffuse-only Lambert surface model.
 */

#ifndef NXR_RENDER_SCENE_MATERIAL_LAMBERT_PARAMETERS_H
#define NXR_RENDER_SCENE_MATERIAL_LAMBERT_PARAMETERS_H

#include "environment-parameters.h"
#include "lit-parameters.h"

namespace XOS::Nerion {

/**
 * @brief Add baked lighting and coverage to a Lambert material before assigning it to a mesh.
 */
struct MeshLambertParameters : MeshLitParameters, MeshEnvironmentParameters {
    /**
     * @brief Optional red-channel occlusion texture affecting indirect illumination only.
     */
    std::shared_ptr<const Texture> ao_map_;

    /**
     * @brief Blend between unoccluded light and the authored occlusion, in [0, 1].
     */
    float ao_map_intensity_{1};

    /**
     * @brief Optional RGB baked irradiance, using the texture's selected UV channel.
     */
    std::shared_ptr<const Texture> light_map_;

    /**
     * @brief Scale baked irradiance before evaluating diffuse reflection.
     */
    float light_map_intensity_{1};

    /**
     * @brief Optional red-channel texture modulating only the environment blend.
     */
    std::shared_ptr<const Texture> specular_map_;

    /**
     * @brief Optional green-channel opacity texture with an independent UV transform.
     * @details Set transparent_ to blend coverage or alpha_test_ to cut out color and shadows.
     */
    std::shared_ptr<const Texture> alpha_map_;

    /**
     * @brief Derive a constant normal per triangle from transformed positions.
     */
    bool flat_shaded_{};
};

}  // namespace XOS::Nerion
#endif
