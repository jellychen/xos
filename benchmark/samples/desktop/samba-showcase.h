/**
 * @file samba-showcase.h
 * @brief Builds a Michelle animation stage with vector graphics on both sides of the 3D layer.
 */

#ifndef NXR_SAMPLES_DESKTOP_SAMBA_SHOWCASE_H
#define NXR_SAMPLES_DESKTOP_SAMBA_SHOWCASE_H

#include "../samba/scene.h"

#include "nerion/animation/mixer.h"
#include "nerion/asset/gltf/gltf-loader.h"
#include "nerion/isolated.h"
#include "nerion/scene/camera/perspective.h"
#include "nerion/scene/scene.h"
#include "nerion/scene/mesh.h"
#include "nerion/scene/light/ambient.h"
#include "nerion/scene/light/directional.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkFontMgr.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkRRect.h"
#if __has_include("include/effects/SkGradient.h")
#include "include/effects/SkGradient.h"
#else
#include "include/effects/SkGradientShader.h"
#endif
#if defined(__APPLE__)
#include "include/ports/SkFontMgr_mac_ct.h"
#elif defined(NXR_SAMBA_DIRECTWRITE)
#include "include/ports/SkTypeface_win.h"
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <stdexcept>
#include <vector>

namespace XOS::Nerion::sample {

/**
 * @brief Configure the 3D portrait within a scaled 960 by 640 composition.
 */
inline void LayoutSambaScene(SceneView& view, Vec2 extent) {
    view.SetBounds({extent.x_ * 0.32f, extent.y_ * 0.065f, extent.x_ * 0.64f, extent.y_ * 0.82f});
}

/**
 * @brief Paint a two-stop glow using explicit sRGB colors on a linear Skia target.
 */
inline void PaintSambaGlow(SkCanvas& canvas, SkPoint center, float radius, SkColor color) {
    const std::array stops{SkColor4f::FromColor(color), SkColor4f::FromColor(color & 0x00ffffff)};
    SkPaint          paint;
    // SkGradient replaced the legacy factory. Both paths use the same clamped color stops.
#if __has_include("include/effects/SkGradient.h")
    paint.setShader(SkShaders::RadialGradient(
        center, radius, {SkGradient::Colors{stops, {}, SkTileMode::kClamp}, {}}));
#else
    paint.setShader(SkGradientShader::MakeRadial(
        center, radius, stops.data(), nullptr, nullptr, static_cast<int>(stops.size()),
        SkTileMode::kClamp));
#endif
    canvas.drawCircle(center.x(), center.y(), radius, paint);
}

/**
 * @brief Paint the retained background with clipped lighting, orbit paths and a stage floor.
 */
inline void PaintSambaStage(SkCanvas& canvas, Vec2 extent) {
    canvas.scale(extent.x_ / 960, extent.y_ / 640);
    canvas.drawColor(0xff101225);
    PaintSambaGlow(canvas, {606, 245}, 555, 0xff3f2559);
    PaintSambaGlow(canvas, {875, 526}, 645, 0xa000606b);

    SkPaint paint;
    paint.setAntiAlias(true);
    const auto stage = SkRRect::MakeRectXY(SkRect::MakeLTRB(312, 34, 924, 574), 28, 28);
    canvas.save();
    canvas.clipRRect(stage, true);
    PaintSambaGlow(canvas, {617, 342}, 296, 0xcb7d3761);
    PaintSambaGlow(canvas, {643, 550}, 260, 0x9d116c76);
    paint.setColor(0x1bffd0b0);
    for (int row = 55; row < 574; row += 22) {
        for (int column = 330; column < 924; column += 22) {
            canvas.drawCircle(static_cast<float>(column), static_cast<float>(row), 0.8f, paint);
        }
    }
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(1.2f);
    paint.setColor(0x5cffae87);
    const auto orbit = SkRect::MakeLTRB(427, 68, 809, 450);
    canvas.drawArc(orbit, 192, 141, false, paint);
    paint.setColor(0x6172f1da);
    canvas.drawArc(orbit.makeOutset(17, 17), 2, 102, false, paint);
    paint.setColor(0x2d8df0d5);
    for (int radius = 94; radius <= 258; radius += 41) {
        canvas.drawOval(
            SkRect::MakeLTRB(
                618 - radius, 531 - radius * 0.16f, 618 + radius, 531 + radius * 0.16f),
            paint);
    }
    canvas.restore();
    paint.setColor(0x448cb8bd);
    canvas.drawRRect(stage, paint);
}

/**
 * @brief Fill outlines from a shared font fixture so the sample compares the same glyphs.
 * @param canvas GPU layer being painted.
 * @param text UTF-8 label from the showcase.
 * @param x Left origin in logical pixels.
 * @param y Baseline in logical pixels.
 * @param size Font height in logical pixels.
 * @param color Fill color for the glyph outlines.
 * @param heading Select the bold face.
 */
inline void PaintSambaText(
    SkCanvas&        canvas,
    std::string_view text,
    float            x,
    float            y,
    float            size,
    SkColor          color,
    bool             heading = false) {
#if defined(__APPLE__) || defined(NXR_SAMBA_DIRECTWRITE)
#if defined(__APPLE__)
    static const auto fonts = SkFontMgr_New_CoreText(nullptr);
#else
    static const auto fonts = SkFontMgr_New_DirectWrite();
#endif
    /*
     * Use the same shipped font on both hosts and fill glyph outlines with Skia.
     * This keeps the comparison independent of each platform's text rasterizer.
     */
    static const auto display =
        fonts ? fonts->makeFromFile(NXR_SAMBA_FONT_ASSETS "/Inter-Bold.ttf") : nullptr;
    static const auto body =
        fonts ? fonts->makeFromFile(NXR_SAMBA_FONT_ASSETS "/Inter-Regular.ttf") : nullptr;
    const auto& face = heading ? display : body;
    if (!face) {
        throw std::runtime_error("The Samba showcase could not load the bundled Inter font");
    }
    SkFont font(face, size);
    font.setHinting(SkFontHinting::kNone);
    std::vector<SkGlyphID> glyphs(text.size());
    glyphs.resize(font.textToGlyphs(text.data(), text.size(), SkTextEncoding::kUTF8, glyphs));
    std::vector<SkPoint> positions(glyphs.size());
    font.getPos(glyphs, positions, {x, y});
    SkPathBuilder outline;
    for (std::size_t index = 0; index < glyphs.size(); ++index) {
        if (const auto path = font.getPath(glyphs[index])) {
            outline.addPath(*path, positions[index].x(), positions[index].y());
        }
    }
    SkPaint paint;
    paint.setColor(color);
    paint.setAntiAlias(true);
    canvas.drawPath(outline.detach(), paint);
#endif
}

/**
 * @brief Paint retained foreground typography, translucent glass panels and a vector beat motif.
 */
inline void PaintSambaHud(SkCanvas& canvas, Vec2 extent) {
    canvas.scale(extent.x_ / 960, extent.y_ / 640);
    SkPaint paint;
    paint.setAntiAlias(true);
    paint.setColor(0xfff6d37b);
    canvas.drawRoundRect(SkRect::MakeXYWH(49, 139, 29, 4), 2, 2, paint);
    PaintSambaText(canvas, "MICHELLE", 49, 122, 16, 0xfff6d37b, true);
    PaintSambaText(canvas, "Samba", 45, 212, 65, 0xfffef1e7, true);
    PaintSambaText(canvas, "Dance", 45, 275, 65, 0xfffef1e7, true);
    PaintSambaText(canvas, "glTF skeletal animation", 50, 310, 16, 0xffdad3e5);

    const auto       panel = SkRRect::MakeRectXY(SkRect::MakeLTRB(45, 390, 282, 552), 20, 20);
    const std::array glaze{SkColor4f::FromColor(0xd72d264e), SkColor4f::FromColor(0xcc182839)};
    const std::array points{SkPoint::Make(45, 390), SkPoint::Make(282, 552)};
#if __has_include("include/effects/SkGradient.h")
    paint.setShader(SkShaders::LinearGradient(
        points.data(), {SkGradient::Colors{glaze, {}, SkTileMode::kClamp}, {}}));
#else
    paint.setShader(SkGradientShader::MakeLinear(
        points.data(), glaze.data(), nullptr, nullptr, static_cast<int>(glaze.size()),
        SkTileMode::kClamp));
#endif
    canvas.drawRRect(panel, paint);
    paint.setShader(nullptr);
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(1);
    paint.setColor(0x5594e0d8);
    canvas.drawRRect(panel, paint);
    paint.setColor(0x3fbbe5e3);
    for (int y = 445; y <= 521; y += 19) {
        canvas.drawLine(62, static_cast<float>(y), 265, static_cast<float>(y), paint);
    }
    SkPathBuilder beat;
    for (int point = 0; point <= 160; ++point) {
        const float   t        = static_cast<float>(point) / 160;
        const float   envelope = 3 + 23 * std::pow(std::abs(std::sin(t * 16.1f)), 3.0f);
        const SkPoint sample{63 + 202 * t, 483 + envelope * std::sin(t * 225)};
        if (point == 0) {
            beat.moveTo(sample);
        } else {
            beat.lineTo(sample);
        }
    }
    paint.setStrokeWidth(1.6f);
    paint.setColor(0xff71e7c5);
    canvas.drawPath(beat.detach(), paint);
    paint.setStyle(SkPaint::kFill_Style);
    PaintSambaText(canvas, "SAMBADANCE", 63, 425, 12, 0xffe5daf4, true);
    paint.setColor(0xff71e7c5);
    canvas.drawCircle(218, 421, 3.5f, paint);
    PaintSambaText(canvas, "LOOP", 227, 425, 10, 0xffbaf6e8, true);

    paint.setColor(0x454bb8ae);
    canvas.drawRect(SkRect::MakeXYWH(47, 587, 865, 1), paint);
    PaintSambaText(canvas, "Skia stage", 48, 614, 13, 0xffb6c8d6);
    PaintSambaText(canvas, "NXR 3D  /  Skia HUD", 762, 614, 13, 0xffb6c8d6);
}

}  // namespace XOS::Nerion::sample
#endif
