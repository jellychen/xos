/**
 * @file environment-parameters.h
 * @brief Cube reflection and refraction settings shared by Basic, Lambert and Phong.
 */

#ifndef NXR_RENDER_SCENE_MATERIAL_ENVIRONMENT_PARAMETERS_H
#define NXR_RENDER_SCENE_MATERIAL_ENVIRONMENT_PARAMETERS_H

#include "../cube-texture.h"
#include "../ibl/panorama-rotation.h"

namespace XOS::Nerion {

/**
 * @brief Set env_map_ to blend a cube with the material's outgoing color.
 */
struct MeshEnvironmentParameters {
    /**
     * @brief Operation applied to the reflected or refracted color and the lit surface.
     */
    enum class Combine {
        /**
         * @brief Scale the surface color by the environment using reflectivity as weight.
         */
        MULTIPLY = 1,
        /**
         * @brief Interpolate from the surface color to the environment.
         */
        MIX,
        /**
         * @brief Add the weighted environment to the surface color.
         */
        ADD
    };

    /**
     * @brief Which surface ray looks up the cube color.
     */
    enum class Mapping {
        /**
         * @brief Reflect the camera ray about the shading normal.
         */
        REFLECTION,
        /**
         * @brief Bend the camera ray through the surface.
         */
        REFRACTION
    };

    /**
     * @brief Optional cube in Three.js loader order or from a live render target.
     * @details A lit classic material with an explicit cube suppresses scene diffuse IBL.
     */
    std::shared_ptr<const CubeTexture> env_map_;

    /**
     * @brief Cube orientation in radians. An explicit cube uses its own order and angles.
     */
    PanoramaRotation env_map_rotation_{};

    /**
     * @brief Blend operation used when the material has an environment cube.
     */
    Combine combine_{Combine::MULTIPLY};

    /**
     * @brief Select reflection or refraction sampling of the environment cube.
     */
    Mapping env_map_mode_{Mapping::REFLECTION};

    /**
     * @brief Strength of the environment blend, normally in [0, 1].
     */
    float reflectivity_{1};

    /**
     * @brief Ratio of air to material indices of refraction, in [0, 1].
     */
    float refraction_ratio_{0.98f};
};

}  // namespace XOS::Nerion
#endif
