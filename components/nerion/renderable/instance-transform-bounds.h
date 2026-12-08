/**
 * @file instance-transform-bounds.h
 * @brief Coefficient intervals for a span of authored instance transforms.
 */

#ifndef NXR_RENDERABLE_INSTANCE_TRANSFORM_BOUNDS_H
#define NXR_RENDERABLE_INSTANCE_TRANSFORM_BOUNDS_H

#include "../core/matrix.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Componentwise affine transform bounds independent of geometry and animation.
 */
struct InstanceTransformBounds {
    /**
     * @brief Lowest authored coefficient for each column and row in the span.
     */
    Matrix minimum_;

    /**
     * @brief Highest authored coefficient for each column and row in the span.
     */
    Matrix maximum_;

    /**
     * @brief Whether an edit has invalidated this node or one of its descendants.
     */
    bool dirty_ = true;
};

}  // namespace XOS::Nerion::Detail
#endif
