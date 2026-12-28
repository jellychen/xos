/**
 * @file inspect-uniforms.h
 * @brief Pack solid viewport parameters into the existing forward material constants.
 */

#ifndef NXR_ADAPTER_INSPECT_UNIFORMS_H
#define NXR_ADAPTER_INSPECT_UNIFORMS_H

#include "../scene/material/inspect-parameters.h"

#include <glm/vec4.hpp>

#include <algorithm>
#include <cmath>

namespace XOS::Nerion::Detail {

/**
 * @brief Sanitize authored factors before evaluating the highlight exponent on the GPU.
 * @param settings Inspect parameters from the recorded material.
 * @param blended Transparent draws bypass the reduced-precision solid material buffer.
 * @return Roughness, metalness, highlight enable and an active tag. A zero tag keeps
 * the existing Matcap projection in the same view-space pipeline.
 */
[[nodiscard]] inline glm::vec4 InspectUniforms(
    const MeshInspectParameters& settings,
    bool                         blended) noexcept {
    /*
     * Non-finite edits must not propagate through a full frame of floating-point post effects.
     */
    const float roughness = std::isfinite(settings.roughness_) ? settings.roughness_ : 0.5f;
    const float metalness = std::isfinite(settings.metalness_) ? settings.metalness_ : 0.0f;

    /*
     * Match Workbench's perceptual remap and byte rounding once per material.
     * Solid surfaces then share one byte between roughness (5 bits) and metalness
     * (3 bits). Reproduce that response without allocating a deferred attachment.
     */
    const auto rough =
        static_cast<unsigned>(255.0f * std::sqrt(std::clamp(roughness, 0.0f, 1.0f)) + 0.5f);
    const auto metal = static_cast<unsigned>(255.0f * std::clamp(metalness, 0.0f, 1.0f) + 0.5f);
    return {
        blended ? float(rough) / 255.0f : float(rough * 31u / 255u) / 31.0f,
        blended ? float(metal) / 255.0f : float(metal * 7u / 255u) / 7.0f,
        settings.specular_highlights_ ? 1.0f : 0.0f,
        1.0f};
}

}  // namespace XOS::Nerion::Detail

#endif
