/**
 * @file reflection-history-pass.h
 * @brief Plans the optional specular correction atlas for one opaque View.
 */

#ifndef NXR_RENDER_POSTPROCESS_PASS_REFLECTION_HISTORY_PASS_H
#define NXR_RENDER_POSTPROCESS_PASS_REFLECTION_HISTORY_PASS_H

#include "../../core/matrix.h"

#include <glm/vec4.hpp>
#include <optional>

namespace XOS::Nerion::Detail {

/**
 * @brief Write a specular correction and receiver guide atlas, with optional temporal input.
 */
struct ReflectionHistoryPass {
    /**
     * @brief Output atlas holding reflected correction on the left and guides on the right.
     */
    unsigned target_;

    /**
     * @brief Compatible published atlas, absent on the first update or in spatial mode.
     */
    std::optional<unsigned> previous_;

    /**
     * @brief Projects a current world position into the published atlas's original View.
     */
    Matrix previous_projection_{1};

    /**
     * @brief Previous world-space eye position and effective history weight.
     */
    glm::vec4 previous_eye_weight_{};

    /**
     * @brief Angular sample phase of a compatible static camera. Zero uses the spatial sequence.
     */
    unsigned sample_phase_{};
};

}  // namespace XOS::Nerion::Detail
#endif
