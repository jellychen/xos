/**
 * @file indirect-history-pass.h
 * @brief Records reprojected diffuse lighting between opaque rasterization and composition.
 */

#ifndef NXR_RENDER_POSTPROCESS_PASS_INDIRECT_HISTORY_PASS_H
#define NXR_RENDER_POSTPROCESS_PASS_INDIRECT_HISTORY_PASS_H

#include "../../core/matrix.h"

#include <glm/vec4.hpp>
#include <optional>

namespace XOS::Nerion::Detail {

/**
 * @brief Reproject a published View history into a distinct writable HDR atlas.
 */
struct IndirectHistoryPass {
    /**
     * @brief Attachment storing the updated diffuse samples and receiver guides side by side.
     */
    unsigned target_;

    /**
     * @brief Previous atlas index, absent when this View starts a new accumulation.
     */
    std::optional<unsigned> previous_;

    /**
     * @brief Zero-to-one clip transform of the published history.
     */
    Matrix previous_projection_{1};

    /**
     * @brief World position of the previous camera and effective history blend weight.
     */
    glm::vec4 previous_eye_weight_{};

    /**
     * @brief Rotation in turns shared by all diffuse rays in this View update.
     */
    float ray_rotation_{};
};

}  // namespace XOS::Nerion::Detail
#endif
