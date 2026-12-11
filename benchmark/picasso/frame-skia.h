/**
 * @file frame-skia.h
 * @brief Shared Skia drawing commands for raster and Metal frame comparisons.
 */

#ifndef XOS_BENCHMARK_PICASSO_FRAME_SKIA_H
#define XOS_BENCHMARK_PICASSO_FRAME_SKIA_H

#include "frame-scene.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkGradientShader.h"

#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace XOS::Picasso::Benchmark {

/**
 * @brief Skia adapter for the shared frame workloads.
 */
class SkiaFrame {
public:

    /**
     * @brief Prepares a raster surface and reusable path, paint and image resources.
     */
    SkiaFrame()
        : SkiaFrame(SkSurfaces::Raster(SkImageInfo::Make(
              kFrameWidth,
              kFrameHeight,
              kBGRA_8888_SkColorType,
              kPremul_SkAlphaType))) {
    }

    /**
     * @brief Prepares identical drawing resources for a supplied CPU or GPU surface.
     * @param surface Retained destination in native premultiplied BGRA format.
     */
    explicit SkiaFrame(sk_sp<SkSurface> surface) : surface_(std::move(surface)) {
        if (!surface_) {
            throw std::runtime_error("Could not allocate the reference surface");
        }
        canvas_ = surface_->getCanvas();
        SkPathBuilder path;
        path.moveTo(1, 23).cubicTo(20, -10, 40, 6, 71, 26).cubicTo(60, 49, 20, 43, 1, 23).close();
        symbol_ = path.detach();
        fill_.setColor(0xff3188ca);
        fill_.setAntiAlias(true);
        stroke_ = fill_;
        stroke_.setColor(0xffeabe50);
        stroke_.setStyle(SkPaint::kStroke_Style);
        stroke_.setStrokeWidth(2.5f);

        constexpr SkPoint kAxis[]{
            { 226, 16},
            {1264, 16}
        };
        constexpr SkColor kColors[]{0xff38547a, 0xff686294};
        header_.setShader(
            SkGradientShader::MakeLinear(kAxis, kColors, nullptr, 2, SkTileMode::kClamp));

        std::vector<std::uint32_t> pixels(kSpriteSize * kSpriteSize);
        for (int y = 0; y < kSpriteSize; ++y) {
            for (int x = 0; x < kSpriteSize; ++x) {
                pixels[static_cast<std::size_t>(y * kSpriteSize + x)] = SpritePixel(x, y);
            }
        }
        const auto layout = SkImageInfo::Make(
            kSpriteSize, kSpriteSize, kBGRA_8888_SkColorType, kPremul_SkAlphaType);
        sprite_ = SkImages::RasterFromPixmapCopy(
            SkPixmap(layout, pixels.data(), kSpriteSize * sizeof(std::uint32_t)));
        if (!sprite_) {
            throw std::runtime_error("Could not allocate the reference sprite");
        }
    }

    /**
     * @brief Replaces the full target before each frame.
     * @param color Opaque native ARGB32 background.
     */
    void Clear(std::uint32_t color) {
        canvas_->clear(color);
    }

    /**
     * @brief Saves state and intersects an integer-aligned clip.
     * @param x Left boundary in pixels.
     * @param y Top boundary in pixels.
     * @param width Rectangle width.
     * @param height Rectangle height.
     */
    void SaveClip(int x, int y, int width, int height) {
        canvas_->save();
        canvas_->clipRect(SkRect::MakeXYWH(x, y, width, height));
    }

    /**
     * @brief Restores the previous transform and clip.
     */
    void Restore() {
        canvas_->restore();
    }

    /**
     * @brief Draws a rectangle with a straight ARGB32 color.
     * @param x Left boundary in pixels.
     * @param y Top boundary in pixels.
     * @param width Rectangle width.
     * @param height Rectangle height.
     * @param color Straight ARGB32 paint color.
     */
    void Rect(int x, int y, int width, int height, std::uint32_t color) {
        solid_.setColor(color);
        canvas_->drawRect(SkRect::MakeXYWH(x, y, width, height), solid_);
    }

    /**
     * @brief Draws the prepared horizontal header gradient.
     * @param x Left boundary in pixels.
     * @param y Top boundary in pixels.
     * @param width Rectangle width.
     * @param height Rectangle height.
     */
    void Header(int x, int y, int width, int height) {
        canvas_->drawRect(SkRect::MakeXYWH(x, y, width, height), header_);
    }

    /**
     * @brief Draws a translated fill or stroke of the cubic silhouette.
     * @param x Horizontal translation in pixels.
     * @param y Vertical translation in pixels.
     * @param outline Whether to use the stroke paint.
     */
    void Symbol(int x, int y, bool outline) {
        canvas_->save();
        canvas_->translate(x, y);
        canvas_->drawPath(symbol_, outline ? stroke_ : fill_);
        canvas_->restore();
    }

    /**
     * @brief Blends one native-size sprite.
     * @param x Left position in pixels.
     * @param y Top position in pixels.
     */
    void Image(int x, int y) {
        canvas_->drawImage(sprite_, x, y);
    }

    /**
     * @brief Marks the end of drawing. The benchmark controls GPU submission and synchronization.
     */
    void Flush() const noexcept {
    }

    /**
     * @brief Reads one row from the CPU surface.
     * @param y Row to read.
     * @return Contiguous premultiplied pixels in the requested row.
     */
    [[nodiscard]] std::span<const std::uint32_t> Row(int y) const {
        SkPixmap pixels;
        if (!surface_->peekPixels(&pixels)) {
            throw std::runtime_error("Could not access reference frame pixels");
        }
        return {pixels.addr32(0, y), kFrameWidth};
    }

private:

    /**
     * @brief Owned reference drawing surface.
     */
    sk_sp<SkSurface> surface_;

    /**
     * @brief Renderer-owned canvas borrowed from the retained surface.
     */
    SkCanvas* canvas_ = nullptr;

    /**
     * @brief Shared antialiased cubic geometry.
     */
    SkPath symbol_;

    /**
     * @brief Immutable sprite with premultiplied alpha.
     */
    sk_sp<SkImage> sprite_;

    /**
     * @brief Fill paint for vector symbols.
     */
    SkPaint fill_;

    /**
     * @brief Stroke paint for vector symbols.
     */
    SkPaint stroke_;

    /**
     * @brief Paint with the horizontal linear shader.
     */
    SkPaint header_;

    /**
     * @brief Dynamic solid rectangle paint.
     */
    SkPaint solid_;
};

}

#endif
