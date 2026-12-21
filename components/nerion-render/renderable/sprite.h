/**
 * @file sprite.h
 * @brief Scene node that faces the current camera.
 */

#ifndef NXR_RENDER_RENDERABLE_SPRITE_H
#define NXR_RENDER_RENDERABLE_SPRITE_H

#include "sprite-material.h"
#include "../core/vec2.h"
#include "../scene/object-3d.h"

namespace XOS::Nerion {

/**
 * @brief Add a textured rectangular sprite to a Scene like any other Object3D.
 * @details Set position_ and scale_ to place and size the rectangle. Its anchor follows the
 * parent transform, while its local axes align with each camera. Use material_.rotation_
 * to rotate in the camera plane. Sprites contribute color and depth to their View.
 */
class Sprite final : public Object3D {
public:

    /**
     * @brief Create a detached sprite with its own material settings.
     * @param material Color, map and raster options. Omit for an opaque white texel.
     */
    explicit Sprite(const SpriteMaterial& material = {}) : material_(material) {
    }

    /**
     * @brief Normalized rotation anchor measured from the lower-left corner.
     * @details The default is the center. Use (0, 0) to place the lower-left corner
     * at position_. Finite values outside the unit square anchor outside the sprite.
     */
    Vec2 center_{0.5f, 0.5f};

    /**
     * @brief Texture, color, cutout, fog and camera-plane controls for the next frame.
     */
    SpriteMaterial material_;
};

}  // namespace XOS::Nerion
#endif
