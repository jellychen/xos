/**
 * @file chart-drawing.h
 * @brief Shared text shaping and sector primitives for chart renderers.
 */

#ifndef NXR_UI_CHART_DRAWING_H
#define NXR_UI_CHART_DRAWING_H

#include "include/core/SkColor.h"
#include "include/core/SkRect.h"
#include "modules/skparagraph/include/DartTypes.h"

#include <memory>
#include <string>
#include <string_view>

class SkCanvas;
class SkPaint;

namespace skia::textlayout {
class Paragraph;
}

namespace XOS::UI::Detail::ChartDrawing {

/**
 * @brief Shape a single chart label with truncation.
 * @param text Display text.
 * @param width Allowed width in logical pixels.
 * @param size Font size in logical pixels.
 * @param color Text ink.
 * @param align Horizontal alignment.
 * @return Owned paragraph, or null for empty text.
 */
[[nodiscard]] std::unique_ptr<skia::textlayout::Paragraph> Shape(
    std::string_view            text,
    float                       width,
    float                       size,
    SkColor                     color,
    skia::textlayout::TextAlign align);

/**
 * @brief Paint a label vertically centered in its bounds.
 * @param canvas Destination.
 * @param value Display text.
 * @param bounds Logical pixel bounds.
 * @param ink Label color.
 * @param align Horizontal alignment.
 * @param size Font size in logical pixels.
 */
void Text(
    SkCanvas&                   canvas,
    std::string_view            value,
    SkRect                      bounds,
    SkColor                     ink,
    skia::textlayout::TextAlign align = skia::textlayout::TextAlign::kLeft,
    float                       size  = 11);

/**
 * @brief Format a value in a compact locale-neutral representation.
 * @param value Number to format.
 * @return Text suitable for a compact label.
 */
[[nodiscard]] std::string Number(double value);

/**
 * @brief Resolve a point on a circle.
 * @param center Circle center in logical pixels.
 * @param radius Circle radius.
 * @param angle Clockwise degrees from twelve o'clock.
 * @return Position in logical pixels.
 */
[[nodiscard]] SkPoint Around(SkPoint center, float radius, double angle);

/**
 * @brief Draw a circle sector or annular sector.
 * @param canvas Destination.
 * @param center Circle center in logical pixels.
 * @param radius Outer radius.
 * @param hole Inner radius, or zero for a solid sector.
 * @param start Start angle clockwise from twelve o'clock.
 * @param end End angle clockwise from twelve o'clock.
 * @param paint Fill paint.
 */
void Sector(
    SkCanvas&      canvas,
    SkPoint        center,
    float          radius,
    float          hole,
    double         start,
    double         end,
    const SkPaint& paint);

}

#endif
