/**
 * @file element-transform.h
 * @brief Stores rare per-element affine transforms without growing the default matrix state.
 */

#ifndef NXR_UI_VIEW_BASE_ELEMENT_TRANSFORM_H
#define NXR_UI_VIEW_BASE_ELEMENT_TRANSFORM_H

#include "include/core/SkMatrix.h"

#include <yoga/Yoga.h>

namespace XOS::UI::Detail {

/**
 * @brief Stores the CSS-style matrix and pivot of a transformed element.
 */
struct ElementTransform {
    /**
     * @brief Element-local affine transform before applying the origin.
     */
    SkMatrix matrix_ = SkMatrix::I();

    /**
     * @brief Horizontal origin in logical pixels or a percentage of the element width.
     */
    YGValue origin_x_ = {50, YGUnitPercent};

    /**
     * @brief Vertical origin in logical pixels or a percentage of the element height.
     */
    YGValue origin_y_ = {50, YGUnitPercent};
};

}

#endif
