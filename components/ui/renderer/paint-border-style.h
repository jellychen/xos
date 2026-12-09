/**
 * @file paint-border-style.h
 * @brief Carries the resolved single border of an element's painted surface.
 */

#ifndef NXR_UI_RENDERER_PAINT_BORDER_STYLE_H
#define NXR_UI_RENDERER_PAINT_BORDER_STYLE_H

#include "include/core/SkColor.h"

namespace XOS::UI::Detail {

/**
 * @brief Appearance of the current inside border after the control resolves its state.
 */
struct PaintBorderStyle {
    /**
     * @brief Thickness in logical or device pixels, as selected by physical_.
     */
    float width_ = 0;

    /**
     * @brief Stroke color, with zero alpha allowing a hidden border.
     */
    SkColor color_ = SK_ColorTRANSPARENT;

    /**
     * @brief Whether the control paints its content inside the border and can combine both fills.
     */
    bool paint_with_background_ = false;

    /**
     * @brief True when thickness remains constant in physical pixels.
     */
    bool physical_ = false;
};

}

#endif
