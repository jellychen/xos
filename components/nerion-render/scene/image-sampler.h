/**
 * @file image-sampler.h
 * @brief Linear texture and environment sampling for scene evaluation.
 */

#ifndef NXR_RENDER_SCENE_IMAGE_SAMPLER_H
#define NXR_RENDER_SCENE_IMAGE_SAMPLER_H

#include "texture.h"

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

namespace XOS::Nerion::Detail {

/**
 * @brief Sample a material texture, applying its channel transform and sampler settings.
 * @param texture Immutable texture.
 * @param uv Interpolated coordinates in the map's selected channel.
 * @param path Use the signed nearest-texel convention for traced material samples.
 * @return Linear RGBA, with straight alpha and a white fallback for empty storage.
 */
[[nodiscard]] glm::vec4
SampleMaterialTexture(const Texture& texture, glm::vec2 uv, bool path = false) noexcept;

/**
 * @brief Sample a projected environment image without a mesh UV transform.
 * @param texture Source image in linear or sRGB encoding.
 * @param uv Normalized coordinates after spherical projection.
 * @param sampling Edge extension and in-level filter.
 * @param forward Match the forward sampler precision for bilinear image filtering.
 * @param cubic Use the separable cubic B-spline instead of the sampler filter.
 * @return Scene-linear sample, or opaque magenta for unavailable pixels.
 */
[[nodiscard]] glm::vec4 SampleProjectedImage(
    const Texture&         texture,
    glm::vec2              uv,
    const TextureSampling& sampling,
    bool                   forward,
    bool                   cubic) noexcept;

/**
 * @brief Sample a padded Nerion cube or prefiltered atlas.
 * @param texture CPU-readable radiance atlas.
 * @param direction World-space unit heading.
 * @param rotation Inverse environment orientation in XYZW order.
 * @param normalizedLevel Atlas position from sharp (zero) to diffuse (one).
 * @return Linear HDR radiance.
 */
[[nodiscard]] glm::vec3 SampleEnvironmentAtlas(
    const Texture&   texture,
    const glm::vec3& direction,
    const glm::vec4& rotation,
    float            normalizedLevel = 0) noexcept;

/**
 * @brief Sample a standard Nerion material cubemap using its edge-padded faces.
 * @param texture Immutable material cubemap atlas.
 * @param direction World-space heading in the cubemap's frame.
 * @return Filtered linear texture color.
 */
[[nodiscard]] glm::vec3 SampleCubeAtlas(
    const Texture&   texture,
    const glm::vec3& direction) noexcept;

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_SCENE_IMAGE_SAMPLER_H
