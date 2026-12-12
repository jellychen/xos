/**
 * @file canvas-region.cc
 * @brief Paints and clips integer pixel sets on the active CPU raster.
 */

#include "canvas.h"
#include "canvas-recorder.h"
#include "recorded-command.h"
#include "composite.h"
#include "rasterizer.h"

namespace XOS::Picasso {

/**
 * @brief Draws the region in user space using the current transform, clip and paint.
 * @param region Pixel set. Strokes follow exterior and hole contours.
 * @param paint Rendering options.
 */
void Canvas::DrawRegion(const Region& region, const Paint& paint) {
#if defined(XOS_PICASSO_HAS_XPU)
    if (device_ && !software_) {
        Draw(region.ToPath(), paint);
        return;
    }
#endif
    if (recorder_) [[unlikely]] {
        recorder_->Add({Detail::RecordedOp::REGION, region, paint});
        return;
    }
    if (paint.style_ == PaintStyle::FILL && !paint.gradient_ && !paint.pattern_ &&
        !Detail::IsUnbounded(paint.operation_) && RasterTransform().IsIdentity() &&
        (PathClip() == nullptr || state_.region_clip_)) {
        const auto bounds  = RasterClip();
        const auto visible = state_.region_clip_
                                 ? region.Combine(*state_.region_clip_, PathOperation::INTERSECTION)
                                 : region;
        for (auto r : visible.Rectangles()) {
            r = r.Intersect(bounds);
            if (!r.IsEmpty()) {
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
            }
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
    UseRaster();
#endif
    if (recorder_) [[unlikely]] {
        recorder_->Add({Detail::RecordedOp::CLEAR_REGION, region, {}, {}, color});
        return;
    }
    auto local = region.Translated(
        -static_cast<int>(state_.origin_.x_), -static_cast<int>(state_.origin_.y_));
    if (state_.region_clip_) {
        local = local.Combine(*state_.region_clip_, PathOperation::INTERSECTION);
    }
    const auto bounds = RasterClip();
    for (auto rect : local.Rectangles()) {
        rect = rect.Intersect(bounds);
        if (rect.IsEmpty()) {
            continue;
        }
        if (const auto* clip = PathClip(); clip && !state_.region_clip_) {
            Detail::RasterFill(
                *raster_,
                rect,
                *clip,
                color,
                FillRule::WINDING,
                BlendOperator::SOURCE,
                Antialias::GRAY,
                0.1);
        } else {
            Detail::RasterFillRectangle(
                *raster_,
                rect,
                rect.left_,
                rect.top_,
                rect.right_ - rect.left_,
                rect.bottom_ - rect.top_,
                color,
                BlendOperator::SOURCE);
        }
    }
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
 * @brief Commits integer bands and their vector perimeter together for general drawing and layers.
 * @param local Complete raster-local clip.
 */
void Canvas::SetRegionClip(Region local) {
    auto outline = std::make_shared<const Path>(local.ToPath());
    state_.clip_ = std::move(outline);
    state_.rect_clip_ =
        local.IsRect() || local.IsEmpty() ? std::optional(local.Bounds()) : std::nullopt;
    state_.region_clip_ = std::move(local);
}

}
