/**
 * @file texture-coordinates.h
 * @brief UV channel selection and affine transform for a texture binding.
 */

#ifndef NXR_RENDER_SCENE_TEXTURE_COORDINATES_H
#define NXR_RENDER_SCENE_TEXTURE_COORDINATES_H

#include "../core/vec2.h"

namespace XOS::Nerion {

/**
 * @brief Use with Texture::WithCoordinates to reuse an image with different UV settings.
 */
struct TextureCoordinates {
    /**
     * @brief TEXCOORD index from zero through three.
     */
    unsigned channel_{};

    /**
     * @brief Translation applied after scaling and rotation, in top-down UV units.
     */
    Vec2 offset_{};

    /**
     * @brief UV scale applied about the origin before rotation.
     */
    Vec2 scale_{1, 1};

    /**
     * @brief Counterclockwise rotation of the UV coordinate axes about the origin, in radians.
     */
    float rotation_{};
};

}  // namespace XOS::Nerion

#endif  // NXR_RENDER_SCENE_TEXTURE_COORDINATES_H
