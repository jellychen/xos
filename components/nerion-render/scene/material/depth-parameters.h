/**
 * @file depth-parameters.h
 * @brief Coverage, displacement and output settings for a mesh depth material.
 */

#ifndef NXR_RENDER_SCENE_MATERIAL_DEPTH_PARAMETERS_H
#define NXR_RENDER_SCENE_MATERIAL_DEPTH_PARAMETERS_H

#include "depth-packing.h"
#include "lit-parameters.h"

namespace XOS::Nerion {

/**
 * @brief Configure the shape and encoding of a depth draw.
 */
struct MeshDepthParameters : private MeshLitParameters {
    /**
     * @brief Discard fragments whose combined base and opacity map coverage is below this value.
     */
    using MeshLitParameters::alpha_test_;

    /**
     * @brief Rasterize both sides of the geometry.
     */
    using MeshLitParameters::double_sided_;

    /**
     * @brief Linear vertex height map, multiplier and additive offset in local units.
     */
    using MeshLitParameters::displacement_bias_;
    using MeshLitParameters::displacement_map_;
    using MeshLitParameters::displacement_scale_;

    /**
     * @brief Optional linear opacity map. Its green channel multiplies the material mask.
     */
    std::shared_ptr<const Texture> alpha_map_;

    /**
     * @brief Grayscale visualization or packed depth for a linear offscreen checkpoint.
     */
    DepthPacking depth_packing_{DepthPacking::BASIC};

    /**
     * @brief Update the depth attachment when a fragment passes depth and coverage tests.
     */
    bool depth_write_{true};

    /**
     * @brief Borrow geometry controls shared with the native vertex and shadow pipelines.
     * @return Controls valid while the depth material is alive.
     */
    [[nodiscard]] const MeshLitParameters& Surface() const noexcept {
        return *this;
    }
};

}  // namespace XOS::Nerion
#endif
