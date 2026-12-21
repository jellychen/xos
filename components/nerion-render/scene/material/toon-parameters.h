/**
 * @file toon-parameters.h
 * @brief Surface controls for banded diffuse lighting.
 */

#ifndef NXR_RENDER_SCENE_MATERIAL_TOON_PARAMETERS_H
#define NXR_RENDER_SCENE_MATERIAL_TOON_PARAMETERS_H

#include "lambert-parameters.h"

namespace XOS::Nerion {

/**
 * @brief Apply a light-response ramp to the shared diffuse surface inputs.
 */
struct MeshToonParameters : private MeshLambertParameters {
    /**
     * @brief Optional linear red-channel ramp from backlighting to frontal light.
     * @details Select nearest texture filtering for hard bands. An empty map uses
     *          the built-in two-level response with a smoothed transition.
     */
    std::shared_ptr<const Texture> gradient_map_;

    /**
     * @brief Independent ambient occlusion, opacity, and baked irradiance inputs.
     */
    using MeshLambertParameters::alpha_map_;
    using MeshLambertParameters::alpha_test_;
    using MeshLambertParameters::ao_map_;
    using MeshLambertParameters::ao_map_intensity_;
    using MeshLambertParameters::light_map_;
    using MeshLambertParameters::light_map_intensity_;

    /**
     * @brief Optional linear normal and height inputs, vertex displacement, and face shading.
     */
    using MeshLambertParameters::bump_map_;
    using MeshLambertParameters::bump_scale_;
    using MeshLambertParameters::displacement_bias_;
    using MeshLambertParameters::displacement_map_;
    using MeshLambertParameters::displacement_scale_;
    using MeshLambertParameters::double_sided_;
    using MeshLambertParameters::flat_shaded_;
    using MeshLambertParameters::normal_map_;
    using MeshLambertParameters::normal_map_space_;
    using MeshLambertParameters::normal_scale_;

    /**
     * @brief Emitted radiance independent of the ramp and scene-light strength.
     */
    using MeshLambertParameters::emissive_;
    using MeshLambertParameters::emissive_intensity_;
    using MeshLambertParameters::emissive_map_;

    /**
     * @brief Borrow the diffuse inputs shared by Lambert and Toon.
     * @return Settings valid while this material remains alive.
     */
    [[nodiscard]] const MeshLambertParameters& Diffuse() const noexcept {
        return *this;
    }
};

}  // namespace XOS::Nerion
#endif
