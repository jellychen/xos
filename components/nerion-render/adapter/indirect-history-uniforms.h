/**
 * @file indirect-history-uniforms.h
 * @brief Native projection constants for the low-resolution diffuse history resolve.
 */

#ifndef NXR_RENDER_ADAPTER_INDIRECT_HISTORY_UNIFORMS_H
#define NXR_RENDER_ADAPTER_INDIRECT_HISTORY_UNIFORMS_H

#include "../postprocess/pass/indirect-history-pass.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Match the two matrices and two vectors of the existing diffuse uniform block.
 */
struct IndirectHistoryUniforms {
    /**
     * @brief Project current receivers into the frame that generated the history.
     */
    Matrix previous_projection_;

    /**
     * @brief Reconstruct a current world position from sampleable device depth.
     */
    Matrix clip_to_world_;

    /**
     * @brief Previous world camera position and effective blend amount.
     */
    glm::vec4 previous_eye_weight_;

    /**
     * @brief Current world camera position and one trace cell's pixel stride.
     */
    glm::vec4 eye_stride_;
};

static_assert(sizeof(IndirectHistoryUniforms) == 160);

}  // namespace XOS::Nerion::Detail
#endif
