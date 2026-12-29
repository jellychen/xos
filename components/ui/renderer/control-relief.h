/**
 * @file control-relief.h
 * @brief Paint the shared bevel, edge highlight and inner shading of native controls.
 */

#ifndef XOS_UI_RENDERER_CONTROL_RELIEF_H
#define XOS_UI_RENDERER_CONTROL_RELIEF_H

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkRRect.h"
#include "include/core/SkShader.h"
#include "include/core/SkTileMode.h"
#if __has_include("include/effects/SkGradient.h")
#include "include/effects/SkGradient.h"
#else
#include "include/effects/SkGradientShader.h"
#endif

#include <cmath>
#include <array>

namespace XOS::UI::Detail {

/**
 * @brief A translucent light pass preserves the resolved theme, hover transition
 * and animated switch fill below it. No offscreen layers or blur filters.
 * @param canvas Canvas borrowed for the drawing operation.
 * @param shape Shape.
 * @param pressed Pressed.
 * @param hover Hover.
 */
inline void
ControlRelief(SkCanvas& canvas, const SkRRect& shape, float pressed = 0, float hover = 0) {
    if (shape.isEmpty()) {
        return;
    }
    const auto rect  = shape.rect();
    const auto shade = [&](SkColor top, SkColor bottom, float height) {
        const SkPoint points[]{
            {0,          rect.top()},
            {0, rect.top() + height}
        };
#if __has_include("include/effects/SkGradient.h")
        const std::array colors{SkColor4f::FromColor(top), SkColor4f::FromColor(bottom)};
        const SkGradient gradient(SkGradient::Colors(colors, SkTileMode::kClamp), {});
        return SkShaders::LinearGradient(points, gradient);
#else
        const SkColor colors[]{top, bottom};
        return SkGradientShader::MakeLinear(points, colors, nullptr, 2, SkTileMode::kClamp);
#endif
    };
    SkPaint paint;
    paint.setAntiAlias(true);
    const auto light = [pressed, hover](float normal, float highlight, float shadow) {
        const float amount =
            (normal + (highlight - normal) * hover) * (1 - pressed) - shadow * pressed;
        return SkColorSetA(
            amount >= 0 ? SK_ColorWHITE : SK_ColorBLACK,
            static_cast<unsigned>(std::abs(amount) + .5f));
    };
    paint.setShader(shade(
        light(10, 19, 16),
        SkColorSetA(0x00000A24, static_cast<unsigned>(6.5f - 3 * pressed)),
        rect.height()));
    canvas.drawRRect(shape, paint);
    if (rect.height() < 8) {
        return;
    }
    SkRRect edge;
    shape.inset(.9f, .9f, &edge);
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(.65f);
    const auto edgeColor = light(29, 34, 18);
    paint.setShader(shade(edgeColor, SkColorSetA(edgeColor, 0), rect.height() * .48f));
    canvas.drawRRect(edge, paint);
}

/**
 * @brief One optical silhouette for slider and switch thumbs. The two short
 * contact shadows move with the center, without changing hit geometry.
 * @param canvas Canvas borrowed for the drawing operation.
 * @param center Center of the target geometry.
 * @param radius Corner radius in local units.
 * @param color Color to apply.
 * @param pressed Pressed.
 */
inline void
ControlThumb(SkCanvas& canvas, SkPoint center, float radius, SkColor color, float pressed) {
    if (radius <= 0) {
        return;
    }
    SkPaint paint;
    paint.setAntiAlias(true);
    const auto x = center.x(), y = center.y();
    paint.setColor(0x14000A20);
    canvas.drawCircle(x, y + 1.1f, radius + .95f, paint);
    paint.setColor(0x29000A20);
    canvas.drawCircle(x, y + .65f, radius + .4f, paint);
    paint.setColor(color);
    canvas.drawCircle(x, y, radius, paint);
    const auto circle = SkRect::MakeXYWH(x - radius, y - radius, radius * 2, radius * 2);
    ControlRelief(canvas, SkRRect::MakeOval(circle), pressed);
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(0);
    paint.setColor(0x34142035);
    canvas.drawCircle(x, y, radius, paint);
}

}

#endif  // XOS_UI_RENDERER_CONTROL_RELIEF_H
