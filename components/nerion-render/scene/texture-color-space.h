/**
 * @file texture-color-space.h
 * @brief RGB encoding of the bytes supplied to a material texture.
 */

#ifndef NXR_RENDER_SCENE_TEXTURE_COLOR_SPACE_H
#define NXR_RENDER_SCENE_TEXTURE_COLOR_SPACE_H

namespace XOS::Nerion {

/**
 * @brief Select how a texture sampler converts RGB bytes into linear shader values.
 */
enum class TextureColorSpace {
    /**
     * @brief Use the bytes as linear values, for example for masks and roughness maps.
     */
    LINEAR,

    /**
     * @brief Decode sRGB before filtering, for example for a PNG base-color map.
     */
    SRGB,
};

}  // namespace XOS::Nerion
#endif
