/**
 * @file element-state-style.h
 * @brief Optional paint overrides for one element state.
 */

#ifndef NXR_UI_VIEW_ATTR_ELEMENT_STATE_STYLE_H
#define NXR_UI_VIEW_ATTR_ELEMENT_STATE_STYLE_H

#include "include/core/SkColor.h"
#include "include/core/SkMatrix.h"

#include <optional>

namespace XOS::UI {

/**
 * @brief Replaces selected paint values without changing an element's layout.
 */
struct ElementStateStyle {
    /**
     * @brief Solid fill replacing the current background.
     */
    std::optional<SkColor> background_;

    /**
     * @brief Color replacing the control's current border or outline.
     */
    std::optional<SkColor> border_color_;

    /**
     * @brief Fraction of this subtree's fully composited output to show.
     */
    std::optional<float> opacity_;

    /**
     * @brief Element-local affine matrix applied after layout.
     */
    std::optional<SkMatrix> transform_;
};

}

#endif
