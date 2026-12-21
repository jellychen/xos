/**
 * @file sprite-material.h
 * @brief Unlit tinted texture and opacity for a camera-facing sprite.
 */

#ifndef NXR_RENDER_RENDERABLE_SPRITE_MATERIAL_H
#define NXR_RENDER_RENDERABLE_SPRITE_MATERIAL_H

#include "../scene/material/basic.h"
#include "../scene/material/sprite-parameters.h"

namespace XOS::Nerion {

/**
 * @brief Set a texture and optional opacity map, then pass this material to Sprite.
 * @details Color values are linear and the renderer uses premultiplied blending.
 */
struct SpriteMaterial : MeshBasicMaterial, SpriteParameters {
    /**
     * @brief Construct a white sprite with texture alpha and depth writing enabled.
     */
    SpriteMaterial()
        : MeshBasicMaterial{
              {1, 1, 1, 1},
              {},
              1.0f,
              true
    } {
    }
};

}  // namespace XOS::Nerion
#endif
