/**
 * @file canvas-region.cc
 * @brief Paints and clips integer pixel sets on raster and GPU targets.
 */

#include "canvas.h"
#include "canvas-recorder.h"
#include "recorded-command.h"
#include "composite.h"
#include "rasterizer.h"
#include "../geometry/region-runs.h"
#include "../opt/fill.h"
#if defined(XOS_PICASSO_HAS_XPU)
#include "../xpu/core/renderer.h"
#include "../xpu/core/paint-source.h"
#endif

#include <cmath>
#include <limits>

namespace XOS::Picasso {

/**
 * @brief Draws the region in user space using the current transform, clip and paint.
 * @param region Pixel set. Strokes follow exterior and hole contours.
 * @param paint Rendering options.
 */
void Canvas::DrawRegion(const Region& region, const Paint& paint) {
    if (recorder_) [[unlikely]] {
        recorder_->Add({Detail::RecordedOp::REGION, region, paint});
        return;
    }
    /*
     * A whole-pixel displacement preserves exact membership and disjointness.
     */
    const auto matrix   = RasterTransform();
    const auto integral = [](double value) {
        return value >= std::numeric_limits<int>::min() &&
               value <= std::numeric_limits<int>::max() && std::trunc(value) == value;
    };
    if (paint.style_ == PaintStyle::FILL && !paint.gradient_ && !paint.pattern_ &&
        matrix.xx_ == 1 && matrix.yy_ == 1 && matrix.xy_ == 0 && matrix.yx_ == 0 &&
        integral(matrix.tx_) && integral(matrix.ty_) && (state_.region_clip_ || !PathClip())) {
        /*
         * Rectangular clips are already folded into bounds. Only disconnected
         * masks require a second ordered cursor during emission.
         */
        const int   dx = static_cast<int>(matrix.tx_), dy = static_cast<int>(matrix.ty_);
        const auto  bounds = RasterClip();
        const auto* clip =
            state_.region_clip_ && !state_.rect_clip_ ? &*state_.region_clip_ : nullptr;
        /*
         * Source replacement needs full opacity. Partial coverage must retain
         * its destination contribution through the general compositor.
         */
        const bool over    = paint.operation_ == BlendOperator::SOURCE_OVER;
        const bool replace = paint.opacity_ == 255 && (paint.operation_ == BlendOperator::SOURCE ||
                                                       paint.operation_ == BlendOperator::CLEAR);
        const auto source  = paint.operation_ == BlendOperator::CLEAR
                                 ? 0u
                                 : Detail::ScalePixel(paint.color_, paint.opacity_);
        if (!paint.opacity_ || (over && !(source >> 24)) ||
            paint.operation_ == BlendOperator::DESTINATION) {
            return;
        }
#if defined(XOS_PICASSO_HAS_XPU)
        if (device_) {
            if (over || replace) {
                device_->DrawRegion(region, dx, dy, bounds, clip, source, replace);
                return;
            }
            Draw(region.ToPath(), paint);
            return;
        }
#endif
        if (over || replace) {
            const auto pixels = raster_->Pixels();
            const auto stride = raster_->StridePixels();
            const bool opaque = replace || (source >> 24) == 255;
            Detail::VisitRegionRuns(region, dx, dy, bounds, clip, [&](PixelRect r) {
                const auto width = static_cast<std::size_t>(r.right_ - r.left_);
                for (int y = r.top_; y < r.bottom_; ++y) {
                    auto* row = pixels.data() + static_cast<std::size_t>(y) * stride + r.left_;
                    if (opaque) {
                        Detail::FillRun(row, width, source);
                    } else {
                        Detail::BlendSpan({row, width}, source);
                    }
                }
            });
        } else {
            Detail::VisitRegionRuns(region, dx, dy, bounds, clip, [&](PixelRect r) {
                Detail::RasterFillRectangle(
                    *raster_,
                    r,
                    r.left_,
                    r.top_,
                    r.right_ - r.left_,
                    r.bottom_ - r.top_,
                    paint.color_,
                    paint.operation_,
                    paint.opacity_);
            });
        }
        return;
    }
    Draw(region.ToPath(), paint);
}

/**
 * @brief Replaces only the specified device pixels inside the current clip.
 * @param region Damage in root device coordinates, independent of the current transform.
 * @param color Premultiplied native ARGB, transparent black by default.
 */
void Canvas::Clear(const Region& region, std::uint32_t color) {
#if defined(XOS_PICASSO_HAS_XPU)
    if (device_ && (state_.region_clip_ || !PathClip())) {
        device_->DrawRegion(
            region,
            -int(state_.origin_.x_),
            -int(state_.origin_.y_),
            RasterClip(),
            state_.region_clip_ && !state_.rect_clip_ ? &*state_.region_clip_ : nullptr,
            color,
            true);
        return;
    }
    if (device_) {
        if (!device_->SupportsBrush(BlendOperator::SOURCE)) {
            throw Xpu::UnsupportedOperation("GPU region replacement under a path clip");
        }
        /*
         * Intersect clip weights with damage bands in device coordinates.
         * The current transform has no effect on a region clear.
         */
        Xpu::Detail::PaintSource paint;
        paint.mode_[1] = unsigned(BlendOperator::SOURCE);
        paint.ink_     = {color, 255, 0, 0};
        Xpu::Detail::PixelSource source{*raster_, 0, 0};
        source.paint_  = &paint;
        source.damage_ = &region;
        source.dx_     = -int(state_.origin_.x_);
        source.dy_     = -int(state_.origin_.y_);
        device_->DrawSource(
            source, RasterClip(), PathClip(), FillRule::WINDING, true, 0.1, 0xffffffffu, false);
        return;
    }
#endif
    if (recorder_) [[unlikely]] {
        recorder_->Add({Detail::RecordedOp::CLEAR_REGION, region, {}, {}, color});
        return;
    }
    const auto* mask = state_.region_clip_ && !state_.rect_clip_ ? &*state_.region_clip_ : nullptr;
    const auto* clip = mask ? nullptr : PathClip();
    const auto  pixels = raster_->Pixels();
    const auto  stride = raster_->StridePixels();
    Detail::VisitRegionRuns(
        region,
        -int(state_.origin_.x_),
        -int(state_.origin_.y_),
        RasterClip(),
        mask,
        [&](PixelRect rect) {
            if (clip) {
                Detail::RasterFill(
                    *raster_,
                    rect,
                    *clip,
                    color,
                    FillRule::WINDING,
                    BlendOperator::SOURCE,
                    Antialias::GRAY,
                    0.1);
                return;
            }
            for (int y = rect.top_; y < rect.bottom_; ++y) {
                Detail::FillRun(
                    pixels.data() + std::size_t(y) * stride + rect.left_,
                    rect.right_ - rect.left_,
                    color);
            }
        });
}

/**
 * @brief Intersects the active clip with a binary region in root device coordinates.
 * @param region Damage or clipping region. Save and Restore preserve this clip.
 */
void Canvas::Clip(const Region& region) {
    if (recorder_) [[unlikely]] {
        recorder_->Add({Detail::RecordedOp::CLIP_REGION, region});
        return;
    }
    auto local =
        region
            .Translated(-static_cast<int>(state_.origin_.x_), -static_cast<int>(state_.origin_.y_))
            .Combine(Region(RasterClip()), PathOperation::INTERSECTION);
    if (state_.region_clip_) {
        local = local.Combine(*state_.region_clip_, PathOperation::INTERSECTION);
    } else if (PathClip()) {
        IntersectClip(local.ToPath(), FillRule::WINDING, 0.1);
        return;
    }
    SetRegionClip(std::move(local));
}

/**
 * @brief Retain canonical bands and defer perimeter tracing until a vector operation needs it.
 * @param local Complete raster-local clip.
 */
void Canvas::SetRegionClip(Region local) {
    state_.clip_.reset();
    state_.rect_clip_ =
        local.IsRect() || local.IsEmpty() ? std::optional(local.Bounds()) : std::nullopt;
    state_.region_clip_ = std::move(local);
}

}
