/**
 * @file chart-drawing.cc
 * @brief Shared text shaping and sector primitives for Skia charts.
 */

#include "chart-drawing.h"
#include "renderer/text/text-layout.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPathBuilder.h"
#include "modules/skparagraph/include/ParagraphBuilder.h"

#include <array>
#include <charconv>
#include <cmath>
#include <numbers>

namespace XOS::UI::Detail::ChartDrawing {
namespace {

constexpr char   kEllipsis[] = "…";
constexpr double kDegrees    = 360.0;

}

/**
 * @brief Creates one shaped and ellipsized chart label, including fallback fonts.
 */
std::unique_ptr<skia::textlayout::Paragraph> Shape(
    std::string_view            text,
    float                       width,
    float                       size,
    SkColor                     color,
    skia::textlayout::TextAlign align) {
    skia::textlayout::TextStyle font;
    font.setFontSize(size);
    font.setColor(color);
    skia::textlayout::ParagraphStyle style;
    style.setTextStyle(font);
    style.setMaxLines(1);
    style.setEllipsis(SkString(kEllipsis));
    style.setTextAlign(align);
    auto builder =
        skia::textlayout::ParagraphBuilder::make(style, GetTextFonts(), GetTextUnicode());
    std::unique_ptr<skia::textlayout::Paragraph> label;
    if (builder && !text.empty() && width > 0) {
        builder->addText(text.data(), text.size());
        label = builder->Build();
        label->layout(width);
    }
    return label;
}

/**
 * @brief Places a one-line label in its allotted rectangle.
 */
void Text(
    SkCanvas&                   canvas,
    std::string_view            value,
    SkRect                      bounds,
    SkColor                     ink,
    skia::textlayout::TextAlign align,
    float                       size) {
    if (const auto label = Shape(value, bounds.width(), size, ink, align)) {
        label->paint(&canvas, bounds.left(), bounds.centerY() - label->getHeight() / 2);
    }
}

/**
 * @brief Formats a locale-neutral numeric value without a fixed precision or length.
 */
std::string Number(double value) {
    std::array<char, 32> bytes{};
    const auto           result = std::to_chars(
        bytes.data(),
        bytes.data() + bytes.size(),
        value == 0 ? 0 : value,
        std::chars_format::general,
        5);
    return result.ec == std::errc{} ? std::string(bytes.data(), result.ptr) : std::string{};
}

/**
 * @brief Converts a normalized sector angle to a local point.
 */
SkPoint Around(SkPoint center, float radius, double angle) {
    const double radians = (angle - 90) * std::numbers::pi / 180;
    return {
        center.x() + radius * static_cast<float>(std::cos(radians)),
        center.y() + radius * static_cast<float>(std::sin(radians))};
}

/**
 * @brief Paints a sector or an annular sector, including the single-slice case.
 */
void Sector(
    SkCanvas&      canvas,
    SkPoint        center,
    float          radius,
    float          hole,
    double         start,
    double         end,
    const SkPaint& paint) {
    const auto outer =
        SkRect::MakeXYWH(center.x() - radius, center.y() - radius, 2 * radius, 2 * radius);
    const auto inner = SkRect::MakeXYWH(center.x() - hole, center.y() - hole, 2 * hole, 2 * hole);
    SkPathBuilder path;
    if (end - start >= kDegrees) {
        path.addOval(outer, SkPathDirection::kCW);
        if (hole > 0) {
            path.addOval(inner, SkPathDirection::kCCW);
        }
    } else {
        const auto tip = Around(center, radius, start);
        path.moveTo(tip).arcTo(
            outer, static_cast<float>(start - 90), static_cast<float>(end - start), false);
        if (hole > 0) {
            path.lineTo(Around(center, hole, end))
                .arcTo(inner, static_cast<float>(end - 90), static_cast<float>(start - end), false);
        } else {
            path.lineTo(center);
        }
        path.close();
    }
    canvas.drawPath(path.detach(), paint);
}

}
