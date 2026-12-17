/**
 * @file trace-texture.h
 * @brief Linear texture and environment sampling for the integrator.
 */

#ifndef NXR_TRACER_TRACE_TEXTURE_H
#define NXR_TRACER_TRACE_TEXTURE_H

#include "../scene/texture.h"

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

namespace XOS::Nerion::Detail {

/**
 * @brief Sample a material texture, applying its channel transform and sampler settings.
 * @param texture Immutable texture.
 * @param uv Interpolated coordinates in the map's selected channel.
 * @return Linear RGBA, with straight alpha and a white fallback for empty storage.
 */
[[nodiscard]] glm::vec4 SampleTraceTexture(const Texture& texture, glm::vec2 uv) noexcept;

/**
 * @brief Sample a padded Nerion cube or prefiltered atlas.
 * @param texture CPU-readable radiance atlas.
 * @param direction World-space unit heading.
 * @param rotation Inverse environment orientation in XYZW order.
 * @param normalizedLevel Atlas position from sharp (zero) to diffuse (one).
 * @return Linear HDR radiance.
 */
[[nodiscard]] glm::vec3 SampleTraceEnvironment(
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
[[nodiscard]] glm::vec3 SampleTraceCube(
    const Texture&   texture,
    const glm::vec3& direction) noexcept;

}  // namespace XOS::Nerion::Detail

#endif  // NXR_TRACER_TRACE_TEXTURE_H
