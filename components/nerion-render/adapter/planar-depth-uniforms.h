/**
 * @file planar-depth-uniforms.h
 * @brief Packed controls for a sampleable mirror capture.
 */

#ifndef NXR_RENDER_ADAPTER_PLANAR_DEPTH_UNIFORMS_H
#define NXR_RENDER_ADAPTER_PLANAR_DEPTH_UNIFORMS_H

#include <glm/vec4.hpp>

namespace XOS::Nerion::Detail {

/**
 * @brief Reconstruct the signed height from the reflected clip position without a full matrix.
 */
struct PlanarDepthUniforms {
    /**
     * @brief Dot with clip position to obtain homogeneous distance from the mirror plane.
     */
    glm::vec4 height_;

    /**
     * @brief Dot with clip position to obtain the homogeneous divisor.
     */
    glm::vec4 divisor_;

    /**
     * @brief Configured maximum height, negated when the distance fade is disabled.
     */
    float range_;

    /**
     * @brief Mirror opacity after its optional camera-angle weight.
     */
    float opacity_;

    /**
     * @brief Reciprocal unclipped perspective far plane for sampling the reflected background.
     */
    float inverse_far_;
};

}  // namespace XOS::Nerion::Detail
#endif
