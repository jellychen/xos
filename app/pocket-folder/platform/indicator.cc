/**
 * @file indicator.cc
 * @brief Rasterizes the small drive with the same Skia renderer as the desktop UI.
 */

#include "indicator.h"
#include <include/core/SkCanvas.h>
#include <include/core/SkPathBuilder.h>
#include <include/core/SkSurface.h>
#include <cmath>
#include <numbers>

namespace XOS::PocketFolder::Platform {

namespace {
/**
 * @brief Draw a high contrast drive silhouette and a lower-right LED.
 * @param index Animation frame, or kFrames for the unlit template.
 * @return RGBA icon on a transparent background.
 */
Pixels Draw(unsigned index) {
    Pixels     output{};
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(kSide, kSide));
    if (!surface) {
        return output;
    }
    auto& canvas = *surface->getCanvas();
    canvas.clear(SK_ColorTRANSPARENT);
    SkPaint paint;
    paint.setAntiAlias(true);
    paint.setColor(0xffe9edf1);
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(3);
    paint.setStrokeCap(SkPaint::kRound_Cap);
    paint.setStrokeJoin(SkPaint::kRound_Join);

    SkPathBuilder casework;
    casework.moveTo(3.5f, 21);
    casework.lineTo(9, 9);
    casework.quadTo(10, 6.5f, 13, 6.5f);
    casework.lineTo(27, 6.5f);
    casework.quadTo(30, 6.5f, 31, 9);
    casework.lineTo(36.5f, 21);
    canvas.drawPath(casework.detach(), paint);
    canvas.drawRoundRect(SkRect::MakeLTRB(3.5f, 19.5f, 36.5f, 32.5f), 4, 4, paint);
    canvas.drawLine(10, 26, 16, 26, paint);

    paint.setStyle(SkPaint::kFill_Style);
    paint.setBlendMode(SkBlendMode::kClear);
    canvas.drawCircle(31, 30, 7.5f, paint);
    if (index < kFrames) {
        const double blend = 0.5 - 0.5 * std::cos(2 * std::numbers::pi * index / kFrames);
        paint.setBlendMode(SkBlendMode::kSrcOver);
        paint.setColor(SkColorSetRGB(
            54 + static_cast<unsigned>(196 * blend),
            210 - static_cast<unsigned>(12 * blend),
            128 - static_cast<unsigned>(60 * blend)));
        canvas.drawCircle(31, 30, 5, paint);
    }
    const auto info =
        SkImageInfo::Make(kSide, kSide, kRGBA_8888_SkColorType, kUnpremul_SkAlphaType);
    (void)surface->readPixels(info, output.data(), kSide * 4, 0, 0);
    return output;
}
}

/**
 * @brief Cache a single shape for the system appearance to tint.
 * @return Drive without the status lamp.
 */
const Pixels& DriveMask() {
    static const auto mask = Draw(kFrames);
    return mask;
}

/**
 * @brief Retrieve a rasterized drive with a smoothly varying green-to-gold activity light.
 * @param frame Frame index, wrapped modulo kFrames.
 * @return Read-only cached pixels.
 */
const Pixels& Indicator(unsigned frame) {
    static const auto cache = [] {
        std::array<Pixels, kFrames> frames{};
        for (unsigned i = 0; i < kFrames; ++i) {
            frames[i] = Draw(i);
        }
        return frames;
    }();
    return cache[frame % kFrames];
}

}  // namespace XOS::PocketFolder::Platform
