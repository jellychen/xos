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

/**
 * @brief Built-in vector marks available to controls and action buttons.
 */
enum class ControlGlyph : unsigned char {
    /**
     * @brief Leave the icon area empty.
     */
    NONE,

    /**
     * @brief Vector symbol for back.
     */
    BACK,

    /**
     * @brief Vector symbol for forward.
     */
    FORWARD,

    /**
     * @brief Vector symbol for up.
     */
    UP,

    /**
     * @brief Vector symbol for down.
     */
    DOWN,

    /**
     * @brief Vector symbol for check.
     */
    CHECK,

    /**
     * @brief Vector symbol for share.
     */
    SHARE,

    /**
     * @brief Vector symbol for more.
     */
    MORE,

    /**
     * @brief Vector symbol for search.
     */
    SEARCH,

    /**
     * @brief Vector symbol for minimize.
     */
    MINIMIZE,

    /**
     * @brief Vector symbol for maximize.
     */
    MAXIMIZE,

    /**
     * @brief Vector symbol for restore.
     */
    RESTORE,

    /**
     * @brief Vector symbol for close.
     */
    CLOSE,

    /**
     * @brief Vector symbol for calendar.
     */
    CALENDAR,

    /**
     * @brief Vector symbol for undo.
     */
    UNDO,

    /**
     * @brief Vector symbol for redo.
     */
    REDO,

    /**
     * @brief Vector symbol for save.
     */
    SAVE,

    /**
     * @brief Vector symbol for open.
     */
    OPEN,

    /**
     * @brief Vector symbol for plus.
     */
    PLUS,

    /**
     * @brief Vector symbol for preview.
     */
    PREVIEW,

    /**
     * @brief Vector symbol for grid.
     */
    GRID,

    /**
     * @brief Vector symbol for export.
     */
    EXPORT
};

/**
 * @brief Map a declarative icon name to a built-in vector glyph.
 * @param name Name used for lookup.
 * @return The matching value, or no value if unavailable.
 */
[[nodiscard]] std::optional<ControlGlyph> ParseControlGlyph(std::string_view name) noexcept;

/**
 * @brief Draw a scalable control symbol inside the requested bounds.
 * @param canvas Canvas borrowed for the drawing operation.
 * @param glyph Vector symbol to draw.
 * @param center Center of the target geometry.
 * @param size Requested dimensions.
 * @param color Color to apply.
 */
void DrawControlGlyph(
    SkCanvas&    canvas,
    ControlGlyph glyph,
    SkPoint      center,
    float        size,
    SkColor      color);

/**
 * @brief Keep full-row hit targets while leaving a three-point gap between painted items.
 * @param canvas Canvas borrowed for the drawing operation.
 * @param bounds Rectangle delimiting the operation.
 * @param color Color to apply.
 * @param weight Weight.
 */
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
