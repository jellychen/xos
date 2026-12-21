/**
 * @file prefiltered-environment.h
 * @brief Internal CPU bake for the cubemap atlas used by the three rendering backends.
 */

#ifndef NXR_RENDER_SCENE_IBL_PREFILTERED_ENVIRONMENT_H
#define NXR_RENDER_SCENE_IBL_PREFILTERED_ENVIRONMENT_H

#include "../texture.h"

#include <glm/vec3.hpp>

#include <functional>

namespace XOS::Nerion::Detail {

/**
 * @brief Highest radiance representable by the compact RGBM environment atlas.
 */
inline constexpr float kRgbmEnvironmentMaximum = 16.0f;

/**
 * @brief Maximum finite linear channel in the half-float environment atlas.
 */
inline constexpr float kHalfEnvironmentMaximum = 65504.0f;

/**
 * @brief Bake seamless GGX reflection levels and cosine irradiance into an environment atlas.
 * @param sample Thread-safe sampler of linear radiance in a unit world-space direction.
 * @param linearAtlas Whether to retain radiance in RGBA16F.
 * @param highResolution Whether the source can supply 512 texels per cubemap face.
 * @return Atlas of filtered levels spanning mirror to diffuse reflection.
 */
[[nodiscard]] std::shared_ptr<const Texture> BakeEnvironment(
    const std::function<glm::vec3(const glm::vec3&)>& sample,
    bool                                              linearAtlas    = false,
    bool                                              highResolution = false);

/**
 * @brief Resample linear radiance into padded cubemap levels for the visible sky.
 * @param sample Thread-safe sampler of linear radiance in a unit world-space direction.
 * @param faceSize Interior width of each sky face, either 512 or 1024 texels.
 * @param lastMip Last box-filtered level, zero to keep only the sharp band.
 * @return Shared RGBA16F atlas with seamless borders.
 */
[[nodiscard]] std::shared_ptr<const Texture> BakeDetailedSky(
    const std::function<glm::vec3(const glm::vec3&)>& sample,
    int                                               faceSize,
    int                                               lastMip);

/**
 * @brief Pack directional-invariant radiance into a single linearly sampled texel.
 * @param radiance Constant linear RGB across the entire environment.
 * @return Texture usable in place of the cubemap atlas at every roughness.
 */
[[nodiscard]] std::shared_ptr<const Texture> BakeUniformEnvironment(const glm::vec3& radiance);

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_SCENE_IBL_PREFILTERED_ENVIRONMENT_H
