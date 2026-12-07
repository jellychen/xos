/**
 * @file prefiltered-environment.h
 * @brief Internal CPU bake for the cubemap atlas used by the three rendering backends.
 */

#ifndef NXR_SCENE_IBL_PREFILTERED_ENVIRONMENT_H
#define NXR_SCENE_IBL_PREFILTERED_ENVIRONMENT_H

#include "../texture.h"

#include <glm/vec3.hpp>

#include <functional>

namespace XOS::Nerion::Detail {

/**
 * @brief Bake seamless GGX reflection levels and cosine irradiance into a reusable RGBM atlas.
 * @param sample Thread-safe sampler of linear radiance in a unit world-space direction.
 * @return Atlas with six levels spanning mirror to diffuse reflection.
 */
[[nodiscard]] std::shared_ptr<const Texture> BakeEnvironment(
    const std::function<glm::vec3(const glm::vec3&)>& sample);

/**
 * @brief Pack directional-invariant radiance into a single linearly sampled texel.
 * @param radiance Constant linear RGB across the entire environment.
 * @return Texture usable in place of the cubemap atlas at every roughness.
 */
[[nodiscard]] std::shared_ptr<const Texture> BakeUniformEnvironment(const glm::vec3& radiance);

}  // namespace XOS::Nerion::Detail

#endif  // NXR_SCENE_IBL_PREFILTERED_ENVIRONMENT_H
