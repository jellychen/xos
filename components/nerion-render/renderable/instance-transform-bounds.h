/**
 * @file instance-transform-bounds.h
 * @brief Coefficient intervals for a span of authored instance transforms.
 */

#ifndef NXR_RENDER_RENDERABLE_INSTANCE_TRANSFORM_BOUNDS_H
#define NXR_RENDER_RENDERABLE_INSTANCE_TRANSFORM_BOUNDS_H

#include "../core/matrix.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Componentwise affine transform bounds independent of geometry and animation.
 */
struct InstanceTransformBounds {
    /**
     * @brief Strongest outstanding edit anywhere in this interval.
     */
    enum class Dirty {
        /**
         * @brief Every coefficient is current.
         */
        CLEAN,

        /**
         * @brief Only the extrema of the translation column must be rebuilt.
         */
        TRANSLATION,

        /**
         * @brief The complete affine interval must be rebuilt.
         */
        MATRIX
    };

    /**
     * @brief Lowest authored coefficient for each column and row in the span.
     */
    Matrix minimum_;

    /**
     * @brief Highest authored coefficient for each column and row in the span.
     */
    Matrix maximum_;

    /**
     * @brief Strongest pending edit in this node or a descendant.
     */
    Dirty dirty_{Dirty::MATRIX};
};

}  // namespace XOS::Nerion::Detail
#endif
