/**
 * @file trace-ggx.h
 * @brief Fractional energy returned by single and multiple microfacet scattering.
 */

#ifndef NXR_RENDER_TRACER_TRACE_GGX_H
#define NXR_RENDER_TRACER_TRACE_GGX_H

#include <glm/vec3.hpp>

#include <span>

namespace XOS::Nerion::Detail {

/**
 * @brief Per-hit optical coefficients defined in trace-surface.h.
 */
struct TraceSurface;

/**
 * @brief Borrow the immutable directional energy tables for device upload.
 * @return Linear float values in roughness-major order, valid for the program lifetime.
 */
[[nodiscard]] std::span<const float> TraceGgxEnergy() noexcept;

/**
 * @brief Resolve view-dependent coefficients once per ray hit.
 * @param surface Shading state with evaluated textures, IOR, metalness and roughness.
 * @param cosine Cosine of the angle between the incident view and the shading normal.
 * @param tint Linear F82 tint for metals.
 * @param intensity Multiplier of the dielectric normal-incidence reflectance.
 * @param multiple Enable the additional energy recovered by multiple scattering.
 */
void PrepareTraceGgx(
    TraceSurface& surface,
    float         cosine,
    glm::vec3     tint,
    float         intensity,
    bool          multiple) noexcept;

}  // namespace XOS::Nerion::Detail

#endif
