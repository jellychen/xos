/**
 * @file texture-sampling.h
 * @brief Device-independent filtering and wrap state for a 2D material texture.
 */

#ifndef NXR_RENDER_SCENE_TEXTURE_SAMPLING_H
#define NXR_RENDER_SCENE_TEXTURE_SAMPLING_H

#include <compare>

namespace XOS::Nerion {

/**
 * @brief Configure sampling before a texture is uploaded to any graphics device.
 */
struct TextureSampling {
    /**
     * @brief Select a nearest texel or linear interpolation within a mip level.
     */
    enum class Filter {
        NEAREST,
        LINEAR
    };

    /**
     * @brief Use the base level, select the nearest level, or blend adjacent levels.
     */
    enum class Mipmap {
        NONE,
        NEAREST,
        LINEAR
    };

    /**
     * @brief Specify how a texture coordinate outside [0, 1] is resolved.
     */
    enum class Wrap {
        CLAMP,
        REPEAT,
        MIRRORED_REPEAT
    };

    /**
     * @brief Filtering used when the texture covers more than one screen pixel per texel.
     */
    Filter magnification_{Filter::LINEAR};

    /**
     * @brief Filtering within a mip level during minification.
     */
    Filter minification_{Filter::LINEAR};

    /**
     * @brief Mip selection for minification. A non-NONE value requests a full mip chain.
     */
    Mipmap mipmap_{Mipmap::NONE};

    /**
     * @brief Horizontal wrapping.
     */
    Wrap wrap_u_{Wrap::CLAMP};

    /**
     * @brief Vertical wrapping.
     */
    Wrap wrap_v_{Wrap::CLAMP};

    /**
     * @brief Compare sampling descriptions for native sampler reuse.
     */
    auto operator<=>(const TextureSampling&) const = default;
};

}  // namespace XOS::Nerion
#endif
