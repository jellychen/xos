/**
 * @file win32-frame-paint.h
 * @brief Rasterize antialiased window corners, frame highlights and perimeter shadows.
 */

#ifndef XOS_UI_BACKEND_PLATFORM_WINDOWS_WIN32_FRAME_PAINT_H
#define XOS_UI_BACKEND_PLATFORM_WINDOWS_WIN32_FRAME_PAINT_H

#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkRRect.h"
#include "include/core/SkSurface.h"
#include "include/core/SkShader.h"
#include "include/core/SkTileMode.h"
#if __has_include("include/effects/SkGradient.h")
#include "include/effects/SkGradient.h"
#else
#include "include/effects/SkGradientShader.h"
#endif

#include <algorithm>
#include <array>
#include <cmath>

namespace XOS::UI::Detail {

/**
 * @brief Native surfaces use physical coordinates. Inline popups use logical
 * coordinates, so a physical pixel there spans 1 / scale canvas units.
 * @param canvas Canvas borrowed for the drawing operation.
 * @param outline Outline.
 * @param scale Scale factor applied to local coordinates.
 * @param pixel Pixel.
 * @param lightFrame Light frame.
 */
inline void PaintFrameEdge(
    SkCanvas&      canvas,
    const SkRRect& outline,
    float          scale,
    float          pixel,
    bool           lightFrame = false) {
    const auto rect = outline.rect();
    const auto h    = rect.height();
    if (h <= 0) {
        return;
    }
    SkPaint paint;
    paint.setAntiAlias(true);
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(pixel);

    /*
     * Keep a light silver keyline on pale windows, including partially covered corner pixels.
     */
    paint.setColor(lightFrame ? 0x528491A7 : 0x360B101A);
    SkRRect stroke;
    outline.inset(.5f * pixel, .5f * pixel, &stroke);
    canvas.drawRRect(stroke, paint);
    const SkPoint stops[]{
        {0,    rect.top()},
        {0, rect.bottom()}
    };
    const float   t = std::min(.25f, 1.4f * outline.radii(SkRRect::kUpperLeft_Corner).y() / h);
    const float   positions[]{0, t, 1.f - t, 1.f};
    const SkColor colors[]{0x50FFFFFF, 0x2DFFFFFF, 0x20FFFFFF, 0x0AFFFFFF};
    paint.setColor(SK_ColorWHITE);
#if __has_include("include/effects/SkGradient.h")
    std::array<SkColor4f, 4> values;
    std::ranges::transform(colors, values.begin(), SkColor4f::FromColor);
    const SkGradient gradient(SkGradient::Colors(values, positions, SkTileMode::kClamp), {});
    paint.setShader(SkShaders::LinearGradient(stops, gradient));
#else
    paint.setShader(SkGradientShader::MakeLinear(stops, colors, positions, 4, SkTileMode::kClamp));
#endif
    paint.setStrokeWidth(pixel * std::max(1.f, .78f * scale));
    outline.inset(1.5f * pixel, 1.5f * pixel, &stroke);
    canvas.drawRRect(stroke, paint);
}

/**
 * @brief Paint the outer shadow into the requested perimeter strip.
 * @param canvas Canvas borrowed for the drawing operation.
 * @param outline Outline.
 * @param scale Scale factor applied to local coordinates.
 * @param pixel Pixel.
 */
inline void PaintFrameShadow(SkCanvas& canvas, const SkRRect& outline, float scale, float pixel) {
    SkPaint paint;
    paint.setAntiAlias(true);
    paint.setStyle(SkPaint::kStroke_Style);

    /*
     * The shadow falls farther below the frame than above it. Each
     * concentric stroke is one physical pixel, even on fractional DPI.
     */
    for (int i = 0; i < 14 * scale; ++i) {
        const float d       = i + .5f;
        const float opacity = 38.f * std::exp(-d / (4.6f * scale));
        paint.setColor(SkColorSetARGB(std::lround(opacity), 8, 14, 24));
        paint.setStrokeWidth(pixel);
        SkRRect stroke;
        outline.inset(-d * pixel, -d * pixel, &stroke);
        canvas.drawRRect(stroke.makeOffset(0, .24f * d * pixel), paint);
    }
}

}

#endif  // XOS_UI_BACKEND_PLATFORM_WINDOWS_WIN32_FRAME_PAINT_H
