/**
 * @file light-grip.h
 * @brief Screen constraints shared by lighting helper painting and picking.
 */
#ifndef NXR_RENDERABLE_LIGHT_GRIP_H
#define NXR_RENDERABLE_LIGHT_GRIP_H

#include <glm/vec2.hpp>

namespace XOS::Nerion {

/**
 * @brief A single projected editor handle, frozen at pointer down for a stable drag.
 */
struct LightGrip {
    /**
     * @brief Semantic control identified by hit testing the light overlay.
     */
    enum class Kind {
        /** @brief Scrub emission without moving the light. */
        ENERGY,
        /** @brief Edit the outer half-angle at the target plane. */
        CONE,
        /** @brief Resize the horizontal sides of a rectangular emitter. */
        WIDTH,
        /** @brief Resize the vertical sides of a rectangular emitter. */
        HEIGHT,
        /** @brief Retarget an aimed emitter without moving its origin. */
        AIM,
        /**
         * @brief Identify the emitter symbol. Translation belongs to the Transformer.
         */
        POSITION
    };

    /**
     * @brief Role, center and signed full-size axis in logical viewport points.
     */
    Kind      kind_ = Kind::ENERGY;
    glm::vec2 center_{};
    glm::vec2 axis_{};
    /**
     * @brief Relative eye-depth slope. Zero for orthographic projections.
     */
    float depth_ = 0;
    /** @brief A screen-space substitute for a clipped or edge-on control. */
    bool proxy_ = false;

    /**
     * @brief Invert the perspective divide for a constrained drag.
     * @param motion Pointer displacement from the initial grab, in logical points.
     * @return Nonnegative scale, saturating before the perspective singularity.
     */
    [[nodiscard]] float Scale(glm::vec2 motion) const noexcept;
};

}
#endif
