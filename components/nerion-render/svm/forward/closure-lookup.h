/**
 * @file closure-lookup.h
 * @brief Full-resolution GGX coefficients and independent film-space ranks.
 */

#ifndef NXR_RENDER_SVM_FORWARD_CLOSURE_LOOKUP_H
#define NXR_RENDER_SVM_FORWARD_CLOSURE_LOOKUP_H

#include "../../scene/material/standard-parameters.h"
#include "../../scene/texture.h"

namespace XOS::Nerion::Detail {

/**
 * @brief First tile stores the split sum and rank, followed by sixteen roughness slices.
 */
inline constexpr PixelSize kClosureLookupSize{64, 64 * 17};

/**
 * @brief Select the integrated GGX table when the specular tint slot is free.
 * @param surface Material before per-draw texture binding.
 * @return True for layers, glass and Principled leaves without a tint texture.
 */
[[nodiscard]] inline bool UsesClosureLookup(const MeshStandardParameters& surface) noexcept {
    return surface.closures_ || IsGlass(surface.microfacet_) ||
           (surface.microfacet_ == MicrofacetModel::PRINCIPLED && !surface.specular_color_map_ &&
            surface.ForwardScattering() != 0);
}

/**
 * @brief Read reflection, selection ranks and the glass integrals from one sampler.
 * @return Process-lifetime linear texture shared by eligible graph surfaces.
 */
[[nodiscard]] const std::shared_ptr<const Texture>& ClosureLookup();

}

#endif
