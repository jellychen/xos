/**
 * @file control-glyph.cc
 * @brief Draws common control glyphs with the same Skia stroke.
 */

#include "control-glyph.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathBuilder.h"

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Stroke a three-point mark centered at a local coordinate.
 * @param canvas Destination canvas.
 * @param center Local point anchoring the mark.
 * @param color Stroke color.
 * @param degrees Rotation about the mark center.
 * @param first First stroke point relative to the mark.
 * @param middle Joint of the stroke.
 * @param last Final stroke point.
 */
void DrawMark(
    SkCanvas& canvas,
    SkPoint   center,
    SkColor   color,
    float     degrees,
    SkPoint   first,
    SkPoint   middle,
    SkPoint   last) {
    SkAutoCanvasRestore restore(&canvas, true);
    canvas.translate(center.x(), center.y());
    if (degrees != 0) {
        canvas.rotate(degrees);
    }
    SkPaint paint;
    paint.setAntiAlias(true);
    paint.setColor(color);
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(1.45f);
    paint.setStrokeCap(SkPaint::kRound_Cap);
    paint.setStrokeJoin(SkPaint::kRound_Join);
    canvas.drawPath(SkPathBuilder().moveTo(first).lineTo(middle).lineTo(last).detach(), paint);
}

}

/**
 * @brief Paint a small check matching the desktop disclosure indicators.
 * @param canvas Destination canvas.
 * @param center Local mark center.
 * @param color Mark color.
 */
void DrawControlCheck(SkCanvas& canvas, SkPoint center, SkColor color) {
    DrawMark(canvas, center, color, 0, {-4, 0}, {-1.3f, 2.5f}, {4, -3});
}

/**
 * @brief Paint a narrow chevron pointing in the requested direction.
 * @param canvas Destination canvas.
 * @param center Local mark center.
 * @param color Mark color.
 * @param degrees Rotation from down in clockwise degrees.
 */
void DrawControlChevron(SkCanvas& canvas, SkPoint center, SkColor color, float degrees) {
    DrawMark(canvas, center, color, degrees, {-3.4f, -1.6f}, {0, 1.6f}, {3.4f, -1.6f});
}

}
