/**
 * @file trace-anisotropy.h
 * @brief Convert graph and imported material parameters to GGX axis controls.
 */

#ifndef NXR_RENDER_TRACER_TRACE_ANISOTROPY_H
#define NXR_RENDER_TRACER_TRACE_ANISOTROPY_H

#include "../scene/material/standard-parameters.h"

#include <glm/common.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace XOS::Nerion::Detail {

/**
 * @brief Encode the roughness convention once per material record.
 * @param material Surface to evaluate before any optional direction texture.
 * @return Positive X multiplier with reciprocal Y for graph lobes, negative
 * texture strength for standard materials and zero for isotropic reflection.
 */
[[nodiscard]] inline float TraceAnisotropy(const MeshStandardParameters& material) noexcept {
    const float amount = material.anisotropy_;
    if (material.microfacet_ == MicrofacetModel::STANDARD) {
        return -std::clamp(amount, 0.f, 1.f);
    }
    if (material.microfacet_ == MicrofacetModel::GLOSSY && std::abs(amount) > 1.e-4f) {
        const float stretch = std::clamp(amount, -0.99f, 0.99f);
        return stretch > 0 ? 1.f - stretch : 1.f / (1.f + stretch);
    }
    if (material.microfacet_ == MicrofacetModel::PRINCIPLED && amount > 0) {
        return 1.f / std::sqrt(1.f - 0.9f * std::min(amount, 1.f));
    }
    return 0;
}

/**
 * @brief Evaluate the two GGX widths after any path roughness regularization.
 * @param roughness Perceptual roughness at this bounce.
 * @param stretch Signed control returned by TraceAnisotropy.
 * @return Tangent and bitangent slope parameters in the local frame.
 */
[[nodiscard]] inline std::array<float, 2> GgxWidths(float roughness, float stretch) noexcept {
    const float alpha = roughness * roughness;
    if (stretch > 0) {
        return {std::min(1.f, alpha * stretch), std::min(1.f, alpha / stretch)};
    }
    return {glm::mix(alpha, 1.f, stretch * stretch), alpha};
}

}  // namespace XOS::Nerion::Detail

#endif
