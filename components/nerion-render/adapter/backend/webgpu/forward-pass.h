/**
 * @file forward-pass.h
 * @brief Fixed camera blend states shared by WebGPU and native Dawn.
 */

#ifndef NXR_NERION_RENDER_ADAPTER_BACKEND_WEBGPU_FORWARD_PASS_H
#define NXR_NERION_RENDER_ADAPTER_BACKEND_WEBGPU_FORWARD_PASS_H

namespace XOS::Nerion::Detail {

/**
 * @brief Stable layout indices in the native and browser pipeline tables.
 */
enum class ForwardPass : unsigned {
    /**
     * @brief Composite premultiplied radiance over the camera backdrop.
     */
    BLEND,

    /**
     * @brief Replace coverage at opaque holdout depths.
     */
    MATTE,

    /**
     * @brief Multiply the existing color without replacing depth or alpha.
     */
    ABSORPTION,

    /**
     * @brief Blend transparent surfaces against the opaque depth without changing it.
     */
    READ_ONLY
};

}

#endif
