/**
 * @file control-glyph.h
 * @brief Draws pixel-scalable marks for custom desktop controls.
 */

#ifndef NXR_UI_RENDERER_CONTROL_GLYPH_H
#define NXR_UI_RENDERER_CONTROL_GLYPH_H

#include "include/core/SkColor.h"
#include "include/core/SkPoint.h"

class SkCanvas;

namespace XOS::UI::Detail {

/**
 * @brief Paint a checkmark centered in a control's indicator slot.
 * @param canvas Destination canvas in logical pixels.
 * @param center Local mark center.
 * @param color Mark color.
 */
void DrawControlCheck(SkCanvas& canvas, SkPoint center, SkColor color);

/**
 * @brief Paint a directional chevron with rounded ends.
 * @param canvas Destination canvas in logical pixels.
 * @param center Local mark center.
 * @param color Mark color.
 * @param degrees Rotation from the downward-facing direction.
 */
void DrawControlChevron(SkCanvas& canvas, SkPoint center, SkColor color, float degrees);

}

#endif
