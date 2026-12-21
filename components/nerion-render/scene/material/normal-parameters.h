/**
 * @file normal-parameters.h
 * @brief Surface settings for a mesh whose color encodes view-space normals.
 */

#ifndef NXR_RENDER_SCENE_MATERIAL_NORMAL_PARAMETERS_H
#define NXR_RENDER_SCENE_MATERIAL_NORMAL_PARAMETERS_H

#include "lit-parameters.h"

namespace XOS::Nerion {

/**
 * @brief Set the normal, height and face options inherited by MeshNormalMaterial.
 */
struct MeshNormalParameters : private MeshLitParameters {
    /**
     * @brief Linear normal texture, its coordinate space, and tangent-axis scales.
     */
    using MeshLitParameters::normal_map_;
    using MeshLitParameters::normal_map_space_;
    using MeshLitParameters::normal_scale_;

    /**
     * @brief Linear height texture and gradient scale used when no normal map is supplied.
     */
    using MeshLitParameters::bump_map_;
    using MeshLitParameters::bump_scale_;

    /**
     * @brief Linear displacement texture, scale and bias in geometry-local units.
     */
    using MeshLitParameters::displacement_bias_;
    using MeshLitParameters::displacement_map_;
    using MeshLitParameters::displacement_scale_;

    /**
     * @brief Show back faces with their normals reversed.
     */
    using MeshLitParameters::double_sided_;

    /**
     * @brief Reconstruct a constant normal per triangle from its transformed positions.
     */
    bool flat_shaded_{};

    /**
     * @brief Borrow the shared surface settings used by the forward vertex and fragment shaders.
     * @return Settings valid while this material is alive.
     */
    [[nodiscard]] const MeshLitParameters& Surface() const noexcept {
        return *this;
    }

protected:

    /**
     * @brief Shared alpha cutoff exposed by derived materials with a color and opacity map.
     */
    using MeshLitParameters::alpha_test_;
};

}  // namespace XOS::Nerion
#endif
