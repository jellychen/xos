/**
 * @file basic.h
 * @brief Unlit material with a uniform tint, optional color texture, and blend settings.
 */

#ifndef NXR_SCENE_MATERIAL_BASIC_H
#define NXR_SCENE_MATERIAL_BASIC_H

#include "../../core/color.h"
#include "basic-options.h"
#include "../texture.h"

namespace XOS::Nerion {

/**
 * @brief Set the tint, texture, and opacity before assigning the material to a Mesh.
 * @details Set opacity_ to 0.5f to render at half opacity. Set transparent_ for authored alpha
 * at full opacity, for example when a color texture contains translucent pixels.
 */
struct MeshBasicMaterial {
    /**
     * @brief Linear tint multiplied by the texture sample.
     */
    Color color_{1, 1, 1, 1};

    /**
     * @brief Optional color map. An empty map samples white.
     */
    std::shared_ptr<const Texture> map_;

    /**
     * @brief Uniform opacity in [0, 1]. Below one automatically enables alpha blending.
     */
    float opacity_{1.0f};

    /**
     * @brief Use tint and texture alpha for blending even when uniform opacity is one.
     */
    bool transparent_{};

    /**
     * @brief Coverage and face settings used when this material selects unlit shading.
     */
    MeshBasicOptions unlit_{};

    /**
     * @brief Apply the Scene's fog to the shaded surface before blending its opacity.
     */
    bool fog_{true};

    /**
     * @brief Render each triangle edge as a one-pixel segment, including in the shadow pass.
     * @details Change this on a mesh to switch between solid and wireframe with the same geometry.
     */
    bool wireframe_{};
};

}  // namespace XOS::Nerion
#endif
