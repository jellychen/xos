/**
 * @file control-glyph.cc
 * @brief Draws common control glyphs with the same Skia stroke.
 */

#include "control-glyph.h"
#include <utility>

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPath.h"

namespace XOS::UI::Detail {

/**
 * @brief Map a declarative icon name to a built-in vector glyph.
 * @param name Name used for lookup.
 * @return The matching value, or no value if unavailable.
 */
std::optional<ControlGlyph> ParseControlGlyph(std::string_view name) noexcept {
    using G = ControlGlyph;
    static constexpr std::pair<std::string_view, G> icons[]{
        {    "none",     G::NONE},
        {    "back",     G::BACK},
        { "forward",  G::FORWARD},
        {      "up",       G::UP},
        {    "down",     G::DOWN},
        {   "check",    G::CHECK},
        {   "share",    G::SHARE},
        {    "more",     G::MORE},
        {  "search",   G::SEARCH},
        {"minimize", G::MINIMIZE},
        {"maximize", G::MAXIMIZE},
        { "restore",  G::RESTORE},
        {   "close",    G::CLOSE},
        {"calendar", G::CALENDAR},
        {    "undo",     G::UNDO},
        {    "redo",     G::REDO},
        {    "save",     G::SAVE},
        {    "open",     G::OPEN},
        {    "plus",     G::PLUS},
        { "preview",  G::PREVIEW},
        {    "grid",     G::GRID},
        {  "export",   G::EXPORT}
    };
    for (const auto& [key, glyph] : icons) {
        if (name == key) {
            return glyph;
        }
    }
    return std::nullopt;
}

/**
 * @brief All stock marks use a common 16-unit artboard and optical centre. Paint
 * directly into the destination, including in builds without SVG decoding.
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
    SkColor      color) {
    using G = ControlGlyph;
    if (size <= 0 || glyph == G::NONE) {
        return;
    }
    SkAutoCanvasRestore restore(&canvas, true);
    canvas.translate(center.x(), center.y());
    canvas.scale(size / 16, size / 16);
    SkPaint pen;
    pen.setAntiAlias(true);
    pen.setColor(color);
    pen.setStyle(SkPaint::kStroke_Style);
    pen.setStrokeWidth(1.35f);
    pen.setStrokeCap(SkPaint::kRound_Cap);
    pen.setStrokeJoin(SkPaint::kRound_Join);
    switch (glyph) {
    case G::NONE: break;
    case G::BACK:
    case G::FORWARD:
        canvas.scale(1.22f, 1.22f);
        DrawControlChevron(canvas, {0, 0}, color, glyph == G::BACK ? 90.f : -90.f);
        break;
    case G::UP:
    case G::DOWN:
        if (glyph == G::DOWN) {
            canvas.rotate(180);
        }
        canvas.drawLine(0, -5, 0, 5, pen);
        canvas.drawLine(-4, -1, 0, -5, pen);
        canvas.drawLine(4, -1, 0, -5, pen);
        break;
    case G::CHECK:
        canvas.scale(1.25f, 1.25f);
        DrawControlCheck(canvas, {0, 0}, color);
        break;
    case G::UNDO:
    case G::REDO:
        if (glyph == G::REDO) {
            canvas.scale(-1, 1);
        }
        canvas.drawLine(-6, -2, -2, -6, pen);
        canvas.drawLine(-6, -2, -2, 2, pen);
        canvas.drawLine(-6, -2, 2, -2, pen);
        canvas.drawArc(SkRect::MakeLTRB(-2, -2, 6, 6), -90, 180, false, pen);
        canvas.drawLine(2, 6, -1, 6, pen);
        break;
    case G::SAVE:
        canvas.drawRoundRect(SkRect::MakeLTRB(-6, -6, 6, 6), 1.5f, 1.5f, pen);
        canvas.drawRect(SkRect::MakeLTRB(-3, 1, 3, 6), pen);
        canvas.drawLine(-2, -3, 2, -3, pen);
        break;
    case G::OPEN:
        canvas.drawLine(-6, -5, -1.5f, -5, pen);
        canvas.drawLine(-1.5f, -5, .5f, -3, pen);
        canvas.drawLine(.5f, -3, 6, -3, pen);
        canvas.drawLine(6, -3, 6, 5, pen);
        canvas.drawLine(6, 5, -6, 5, pen);
        canvas.drawLine(-6, 5, -6, -5, pen);
        canvas.drawLine(-6, -.5f, 6, -.5f, pen);
        break;
    case G::PLUS:
        canvas.drawLine(-5, 0, 5, 0, pen);
        canvas.drawLine(0, -5, 0, 5, pen);
        break;
    case G::PREVIEW:
        canvas.drawOval(SkRect::MakeLTRB(-7, -4.5f, 7, 4.5f), pen);
        canvas.drawCircle(0, 0, 2, pen);
        break;
    case G::GRID:
        for (float x : {-6.f, 1.f}) {
            for (float y : {-6.f, 1.f}) {
                canvas.drawRoundRect(SkRect::MakeXYWH(x, y, 5, 5), .75f, .75f, pen);
            }
        }
        break;
    case G::EXPORT:
        canvas.drawLine(-6, 2, -6, 6, pen);
        canvas.drawLine(-6, 6, 6, 6, pen);
        canvas.drawLine(6, 6, 6, 2, pen);
        canvas.drawLine(0, -6, 0, 2, pen);
        canvas.drawLine(-3.5f, -2.5f, 0, -6, pen);
        canvas.drawLine(3.5f, -2.5f, 0, -6, pen);
        break;
    case G::MORE:
        pen.setStyle(SkPaint::kFill_Style);
        for (float x : {-5.f, 0.f, 5.f}) {
            canvas.drawCircle(x, 0, 1.38f, pen);
        }
        break;
    case G::SEARCH:
        canvas.drawCircle(-1.5f, -1.5f, 4.6f, pen);
        canvas.drawLine(1.8f, 1.8f, 6.f, 6.f, pen);
        break;
    case G::SHARE: {
        static const auto tray = SkPath::Polygon(
            {
                {-3.5f, -1},
                {-5.5f, -1},
                {-5.5f,  6},
                { 5.5f,  6},
                { 5.5f, -1},
                { 3.5f, -1}
        },
            false);
        canvas.drawPath(tray, pen);
        canvas.drawLine(0, 2, 0, -6.5f, pen);
        canvas.drawLine(-3, -3.5f, 0, -6.5f, pen);
        canvas.drawLine(3, -3.5f, 0, -6.5f, pen);
        break;
    }
    case G::CALENDAR:
        pen.setStrokeWidth(1.25f);
        canvas.drawRoundRect(SkRect::MakeLTRB(-6, -5, 6, 6), 2.1f, 2.1f, pen);
        canvas.drawLine(-5.5f, -1.5f, 5.5f, -1.5f, pen);
        for (float x : {-3.f, 3.f}) {
            canvas.drawLine(x, -6.5f, x, -3.8f, pen);
        }
        pen.setStyle(SkPaint::kFill_Style);
        canvas.drawCircle(2.4f, 2.2f, 1.25f, pen);
        break;
    case G::CLOSE:
        canvas.drawLine(-4.5f, -4.5f, 4.5f, 4.5f, pen);
        canvas.drawLine(-4.5f, 4.5f, 4.5f, -4.5f, pen);
        break;
    case G::MINIMIZE: canvas.drawLine(-5, 0, 5, 0, pen); break;
    case G::MAXIMIZE: canvas.drawRoundRect(SkRect::MakeXYWH(-4.5f, -4.5f, 9, 9), 1, 1, pen); break;
    case G::RESTORE:
        canvas.save();
        canvas.clipRect(SkRect::MakeXYWH(-5, -3, 8, 8), SkClipOp::kDifference, true);
        canvas.drawRoundRect(SkRect::MakeXYWH(-3, -5, 8, 8), 1, 1, pen);
        canvas.restore();
        canvas.drawRoundRect(SkRect::MakeXYWH(-5, -3, 8, 8), 1, 1, pen);
        break;
    }
}

/**
 * @brief Paint selection feedback behind the menu item.
 * @param canvas Canvas borrowed for the drawing operation.
 * @param bounds Rectangle delimiting the operation.
 * @param color Color to apply.
 * @param weight Weight.
 */
void DrawMenuHighlight(SkCanvas& canvas, const SkRect& bounds, SkColor color, float weight) {
    if (weight <= 0) {
        return;
    }
    const auto rect = bounds.makeInset(1, 1.5f);
    if (rect.isEmpty()) {
        return;
    }
    SkPaint paint;
    paint.setAntiAlias(true);
    paint.setColor(color);
    paint.setAlphaf(paint.getAlphaf() * weight);
    canvas.drawRoundRect(rect, 6, 6, paint);
}

namespace {

/**
 * @brief Stroke a three-point mark centered at a local coordinate.
 * @param canvas Destination canvas.
 * @param center Local point anchoring the mark.
 * @param color Stroke color.
 * @param degrees Rotation about the mark center.
 * @param path Immutable three-point mark in local coordinates.
 */
void DrawMark(SkCanvas& canvas, SkPoint center, SkColor color, float degrees, const SkPath& path) {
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
    canvas.drawPath(path, paint);
}

}

/**
 * @brief Paint a small check matching the desktop disclosure indicators.
 * @param canvas Destination canvas.
 * @param center Local mark center.
 * @param color Mark color.
 */
void DrawControlCheck(SkCanvas& canvas, SkPoint center, SkColor color) {
    static const auto check = SkPath::Polygon(
        {
            {   -4,    0},
            {-1.3f, 2.5f},
            {    4,   -3}
    },
        false);
    DrawMark(canvas, center, color, 0, check);
}

/**
 * @brief Paint a narrow chevron pointing in the requested direction.
 * @param canvas Destination canvas.
 * @param center Local mark center.
 * @param color Mark color.
 * @param degrees Rotation from down in clockwise degrees.
 */
void DrawControlChevron(SkCanvas& canvas, SkPoint center, SkColor color, float degrees) {
    static const auto chevron = SkPath::Polygon(
        {
            {-3.4f, -1.6f},
            {    0,  1.6f},
            { 3.4f, -1.6f}
    },
        false);
    DrawMark(canvas, center, color, degrees, chevron);
}

}
