/**
 * @file outline-stroke.h
 * @brief Describe a resolution-independent path outline.
 */

#ifndef XOS_UI_RENDERER_OUTLINE_STROKE_H
#define XOS_UI_RENDERER_OUTLINE_STROKE_H

#include "background-fill.h"

namespace XOS::UI {

/**
 * @brief Painted above content. Alignment does not change the Yoga layout or hit target.
 */
struct OutlineStroke {
    /**
     * @brief Position of the stroke relative to the shape boundary.
     */
    enum class Align {
        /**
         * @brief Inside align for the outline stroke.
         */
        INSIDE,

        /**
         * @brief Center align for the outline stroke.
         */
        CENTER,

        /**
         * @brief Outside align for the outline stroke.
         */
        OUTSIDE
    };

    /**
     * @brief Horizontal extent used for layout and drawing.
     */
    float width_ = 1;

    /**
     * @brief Paint source applied to the stroke outline.
     */
    BackgroundFill paint_;

    /**
     * @brief Placement of the stroke relative to the shape boundary.
     */
    Align align_ = Align::INSIDE;

    /**
     * @brief Alternating painted and transparent lengths along the path.
     */
    Common::SmallVector<float, 2> dashes_;

    /**
     * @brief Offset into the repeated dash pattern.
     */
    float phase_ = 0;

    /**
     * @brief Compare the stored values for equality.
     * @return True when both values compare equal.
     */
    bool operator==(const OutlineStroke&) const = default;
};

}  // namespace XOS::UI

#endif  // XOS_UI_RENDERER_OUTLINE_STROKE_H
