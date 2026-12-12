/**
 * @file canvas-text.cc
 * @brief Draws measured UTF-8 glyph outlines through the standard Canvas paint pipeline.
 */

#include "canvas.h"
#include "canvas-recorder.h"
#include "recorded-command.h"
#if defined(XOS_PICASSO_COVERAGE_CACHE)
#include "text-tile.h"
#endif

namespace XOS::Picasso {

/**
 * @brief Lays out a string at the requested size and reuses the normal text drawing operation.
 * @param text UTF-8 input.
 * @param baseline User-space origin of the first baseline.
 * @param cache Font metrics and outlines.
 * @param paint Paint applied to the complete text.
 * @param options Line layout settings.
 */
void Canvas::DrawText(
    std::string_view   text,
    Point              baseline,
    GlyphCache&        cache,
    const Paint&       paint,
    const TextOptions& options) {
#if defined(XOS_PICASSO_HAS_XPU)
    if (device_ && !software_) {
        DrawText(*cache.Layout(text, options), baseline, paint);
        return;
    }
#endif
    if (recorder_) [[unlikely]] {
        DrawText(*cache.Layout(text, options), baseline, paint);
        return;
    }
#if defined(XOS_PICASSO_COVERAGE_CACHE)
    /*
     * Binary scan conversion can join one-pixel gaps across glyph boundaries.
     * Submit the entire run to that converter so its winding decisions are preserved.
     */
    const auto transform = RasterTransform();
    if (paint.antialias_ == Antialias::GRAY && transform.xx_ == 1 && transform.yy_ == 1 &&
        transform.xy_ == 0 && transform.yx_ == 0 && paint.style_ == PaintStyle::FILL &&
        paint.fill_rule_ != FillRule::EVEN_ODD && paint.operation_ == BlendOperator::SOURCE_OVER &&
        !paint.pattern_ && !paint.gradient_ && !PathClip() &&
        Detail::TextTile::Draw(
            *raster_,
            RasterClip(),
            text,
            cache,
            options,
            transform.Map(baseline),
            paint.antialias_,
            paint.tolerance_,
            paint.color_,
            paint.opacity_)) {
        return;
    }
#endif
    DrawText(*cache.Layout(text, options), baseline, paint);
}

/**
 * @brief Uses one path operation for all glyphs, including unbounded compositing operators.
 * @param layout Measured glyph geometry.
 * @param baseline First baseline in user coordinates.
 * @param paint Rendering settings.
 */
void Canvas::DrawText(const TextLayout& layout, Point baseline, const Paint& paint) {
    if (recorder_) [[unlikely]] {
        recorder_->Add({Detail::RecordedOp::PATH, layout.outline_, paint, baseline});
        return;
    }
    if (!layout.Outline().Commands().empty()) {
        const Affine shift{.tx_ = baseline.x_, .ty_ = baseline.y_};
        DrawPlaced(layout.Outline(), paint, shift.FollowedBy(RasterTransform()), layout.outline_);
    }
}

}
