/**
 * @file control-glyph.h
 * @brief Draws pixel-scalable marks for custom desktop controls.
 */

#ifndef NXR_UI_RENDERER_CONTROL_GLYPH_H
#define NXR_UI_RENDERER_CONTROL_GLYPH_H

#include "include/core/SkColor.h"
#include "include/core/SkPoint.h"
#include "include/core/SkRect.h"

#include <optional>
#include <string_view>

class SkCanvas;

namespace XOS::UI::Detail {

enum class ControlGlyph : unsigned char {
    None, Back, Forward, Up, Down, Check, Share, More, Search, Minimize, Maximize, Restore, Close, Calendar, Undo, Redo, Save, Open, Plus, Preview, Grid, Export
};

[[nodiscard]] std::optional<ControlGlyph> ParseControlGlyph(std::string_view name) noexcept;
void DrawControlGlyph(SkCanvas& canvas, ControlGlyph glyph, SkPoint center, float size, SkColor color);

// Keep full-row hit targets while leaving a three-point gap between painted items.
void DrawMenuHighlight(SkCanvas& canvas, const SkRect& bounds, SkColor color, float weight);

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
