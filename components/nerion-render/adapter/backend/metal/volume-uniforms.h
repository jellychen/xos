/**
 * @file volume-uniforms.h
 * @brief Camera-dependent scalar-field constants for the procedural volume stages.
 */

#ifndef NXR_RENDER_METAL_VOLUME_UNIFORMS_H
#define NXR_RENDER_METAL_VOLUME_UNIFORMS_H

#include "../../../core/matrix.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Match the aligned columns in NxrVolumeControls without relying on float3 packing.
 */
struct MetalVolumeUniforms {
    /**
     * @brief Node-to-clip, near-plane reconstruction and homogeneous ray derivative.
     */
    Matrix forward_, inverse_, direction_;

    /**
     * @brief Texel shift and scalar threshold.
     */
    glm::vec4 offset_;

    /**
     * @brief Physical box dimensions and transfer ramp width, zero for grayscale.
     */
    glm::vec4 span_;

    /**
     * @brief Clip-coordinate scale per pixel and scalar transfer bounds.
     */
    glm::vec4 raster_;

    /**
     * @brief Classification mode, intervals, interpolation and refinement switches.
     */
    glm::uvec4 settings_;
};

}  // namespace XOS::Nerion::Detail

#endif
