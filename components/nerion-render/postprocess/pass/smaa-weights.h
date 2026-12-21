/**
 * @file smaa-weights.h
 * @brief Backend-neutral edge search and area lookup stage for SMAA.
 */

#ifndef NXR_RENDER_POSTPROCESS_SMAA_WEIGHTS_H
#define NXR_RENDER_POSTPROCESS_SMAA_WEIGHTS_H

namespace XOS::Nerion::Detail {

/**
 * @brief Resolve edge runs into four directional blend weights using the immutable atlas.
 */
struct SmaaWeightsPass {
    /**
     * @brief Completed two-channel edge mask.
     */
    unsigned source_;

    /**
     * @brief Floating-point scratch texture receiving the directional areas.
     */
    unsigned target_;
};

}  // namespace XOS::Nerion::Detail
#endif
