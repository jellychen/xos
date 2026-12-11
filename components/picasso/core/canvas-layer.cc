/**
 * @file canvas-layer.cc
 * @brief Cropped CPU layers, isolated filtering, and save-stack composition.
 */

#include "canvas-layer.h"
#include "canvas-recorder.h"
#include "recorded-command.h"

#include "composite.h"
#include "failure.h"
#include "rasterizer.h"
#include "../geometry/path-operation.h"
#include "../geometry/raster-bounds.h"
#include "../geometry/rasterize.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace XOS::Picasso {

namespace {

/**
 * @brief Computes a conservative pixel crop from a clip's curve control hull.
 * @param clip Raster-local clipping path, or null for the full image.
 * @param parent Raster whose image edges limit the layer.
 * @return Integer layer bounds contained by the raster.
 */
Detail::RasterBounds CropBounds(const Path* clip, const Image& parent) noexcept {
    if (clip == nullptr) {
        return {0, 0, parent.Width(), parent.Height()};
    }
    /*
     * The convex hull of the control points bounds each curve without flattening.
     */
    double left   = parent.Width();
    double top    = parent.Height();
    double right  = 0;
    double bottom = 0;
    for (const auto& command : clip->Commands()) {
        const int count = command.verb_ == PathVerb::CLOSE   ? 0
                          : command.verb_ == PathVerb::CUBIC ? 3
                                                             : 1;
        for (int i = 0; i < count; ++i) {
            const auto point = command.points_[i];
            left             = std::min(left, point.x_);
            top              = std::min(top, point.y_);
            right            = std::max(right, point.x_);
            bottom           = std::max(bottom, point.y_);
        }
    }
    if (left >= right || top >= bottom) {
        return {};
    }
    return {
        static_cast<int>(std::max(0.0, std::floor(left))),
        static_cast<int>(std::max(0.0, std::floor(top))),
        static_cast<int>(std::min<double>(parent.Width(), std::ceil(right))),
        static_cast<int>(std::min<double>(parent.Height(), std::ceil(bottom))),
    };
}

/**
 * @brief Tests whether rectangle edges already match the integer raster crop.
 * @param a Mapped first corner.
 * @param b Mapped opposite corner.
 * @return Whether the rectangle needs no fractional coverage.
 */
bool IsPixelAligned(Point a, Point b) noexcept {
    return std::floor(a.x_) == a.x_ && std::floor(a.y_) == a.y_ && std::floor(b.x_) == b.x_ &&
           std::floor(b.y_) == b.y_;
}

/**
 * @brief Copies a contained rectangle into a tightly packed image.
 * @param source Raster containing the rectangle.
 * @param destination Packed image with the extent of the rectangle.
 * @param x Horizontal origin in the source.
 * @param y Vertical origin in the source.
 */
void CopyRegion(const Image& source, Image& destination, int x, int y) noexcept {
    const auto input  = source.Pixels();
    const auto output = destination.Pixels();
    const auto width  = static_cast<std::size_t>(destination.Width());
    const auto stride = source.StridePixels();
    for (int row = 0; row < destination.Height(); ++row) {
        std::ranges::copy(
            input.subspan(static_cast<std::size_t>(y + row) * stride + x, width),
            output.subspan(static_cast<std::size_t>(row) * width, width).begin());
    }
}

/**
 * @brief Captures the backdrop crop with the full filter support available at every pixel.
 * @param parent Parent raster with the already drawn background.
 * @param crop Output bounds relative to the parent.
 * @param blur Gaussian backdrop filter.
 * @return Filtered pixels cropped to the layer output.
 */
std::unique_ptr<Image>
CaptureBackdrop(const Image& parent, Detail::RasterBounds crop, const GaussianBlur& blur) {
    const auto [radiusX, radiusY] = blur.PixelSupport();
    const int left                = std::max(0, crop.left_ - radiusX);
    const int top                 = std::max(0, crop.top_ - radiusY);
    /*
     * Cap the right edges before addition to avoid overflow on very tall images.
     */
    const int right  = crop.right_ + std::min(radiusX, parent.Width() - crop.right_);
    const int bottom = crop.bottom_ + std::min(radiusY, parent.Height() - crop.bottom_);
    auto      padded = std::make_unique<Image>(right - left, bottom - top);
    CopyRegion(parent, *padded, left, top);
    blur.Apply(*padded, *padded);
    if (left == crop.left_ && top == crop.top_ && right == crop.right_ && bottom == crop.bottom_) {
        return padded;
    }
    auto backdrop = std::make_unique<Image>(crop.right_ - crop.left_, crop.bottom_ - crop.top_);
    CopyRegion(*padded, *backdrop, crop.left_ - left, crop.top_ - top);
    return backdrop;
}

}

/**
 * @brief Maps user coordinates into the current cropped or root image.
 * @return Raster-local transform.
 */
Affine Canvas::RasterTransform() const noexcept {
    auto transform = state_.transform_;
    transform.tx_ -= state_.origin_.x_;
    transform.ty_ -= state_.origin_.y_;
    return transform;
}

/**
 * @brief Saves the transform and shared clip without masking or copying pixels.
 */
void Canvas::Save() {
    if (recorder_) [[unlikely]] {
        recorder_->Add({Detail::RecordedOp::SAVE});
        return;
    }
    saved_.emplace_back(state_, nullptr);
}

/**
 * @brief Captures a layer with bounds inferred from the clip.
 * @param paint Settings for the eventual layer composition.
 */
void Canvas::SaveLayer(const Paint& paint) {
    if (recorder_) [[unlikely]] {
        recorder_->Add({Detail::RecordedOp::LAYER, {}, paint});
        return;
    }
    BeginLayer(std::nullopt, paint);
}

/**
 * @brief Captures a layer with an explicit user-space boundary.
 * @param bounds User-space rectangle constraining the output.
 * @param paint Settings for the eventual layer composition.
 */
void Canvas::SaveLayer(Rect bounds, const Paint& paint) {
    if (recorder_) [[unlikely]] {
        recorder_->Add({Detail::RecordedOp::LAYER, bounds, paint});
        return;
    }
    BeginLayer(bounds, paint);
}

/**
 * @brief Allocates the layer and its optional backdrop before changing canvas state.
 * @param bounds Optional user boundary that intersects the saved parent clip.
 * @param paint Drawing configuration retained until restoration.
 */
void Canvas::BeginLayer(std::optional<Rect> bounds, const Paint& paint) {
    auto  layer         = std::make_unique<Layer>();
    auto& record        = *layer;
    record.target_      = raster_;
    record.paint_       = paint;
    record.output_clip_ = state_.clip_;

    /*
     * Preserve precise rotated or fractional edges for restoration. An axis-aligned
     * pixel rectangle without an existing clip is represented by its cropped size.
     */
    bool aligned = false;
    if (bounds) {
        if (!(bounds->width_ >= 0 && bounds->height_ >= 0)) {
            Detail::Fail<std::invalid_argument>("Picasso layer bounds must be nonnegative");
        }
        Path local;
        local.AddRectangle({bounds->x_, bounds->y_}, bounds->width_, bounds->height_);
        const auto matrix  = RasterTransform();
        auto       outline = TransformPath(local, matrix);
        if (record.output_clip_) {
            outline = CombinePaths(outline, *record.output_clip_, PathOperation::INTERSECTION);
        } else {
            const Point a = matrix.Map({bounds->x_, bounds->y_});
            const Point b = matrix.Map({bounds->x_ + bounds->width_, bounds->y_ + bounds->height_});
            aligned       = matrix.xy_ == 0.0 && matrix.yx_ == 0.0 && IsPixelAligned(a, b);
        }
        record.output_clip_ = std::make_shared<const Path>(std::move(outline));
    }
    if (bounds && (bounds->width_ == 0 || bounds->height_ == 0)) {
        record.output_clip_ = std::make_shared<const Path>();
    }
    const auto crop = CropBounds(record.output_clip_.get(), *raster_);
    record.x_       = crop.left_;
    record.y_       = crop.top_;
    record.content_.emplace(
        crop.IsEmpty() || paint.opacity_ == 0 ? 0 : crop.right_ - crop.left_,
        crop.IsEmpty() || paint.opacity_ == 0 ? 0 : crop.bottom_ - crop.top_);
    if (aligned) {
        record.output_clip_.reset();
    }
    if (paint.background_blur_ && !record.content_->Pixels().empty()) {
        record.background_ = CaptureBackdrop(*raster_, crop, *paint.background_blur_);
    }

    /*
     * Clip the group once on restore so overlapping draws share the same edge coverage.
     */
    saved_.emplace_back(state_, std::move(layer));
    raster_ = &*record.content_;
    state_.origin_.x_ += record.x_;
    state_.origin_.y_ += record.y_;
    ResetClip();
}

/**
 * @brief Filters the isolated image and blends it against the optionally blurred backdrop.
 * @param record Saved layer with parent destination and drawing configuration.
 */
void Canvas::CompositeLayer(const Layer& record) {
    const auto& paint = record.paint_;
    if (record.content_->Pixels().empty()) {
        return;
    }

    /*
     * Finish all potentially allocating operations before modifying the parent.
     * Keeping the original layer intact also permits retrying a failed Restore.
     */
    std::unique_ptr<Image> filtered;
    if (paint.content_blur_) {
        filtered = paint.content_blur_->Apply(*record.content_);
    }
    if (paint.layer_color_filter_) {
        if (!filtered) {
            filtered = std::make_unique<Image>(record.content_->Width(), record.content_->Height());
            std::ranges::copy(record.content_->Pixels(), filtered->Pixels().begin());
        }
        paint.layer_color_filter_->Apply(*filtered);
    }
    const Image& content = filtered ? *filtered : *record.content_;
    Image&       parent  = *record.target_;
    if (!record.output_clip_ && !record.background_) {
        Detail::RasterBlit(
            parent,
            {0, 0, parent.Width(), parent.Height()},
            content,
            record.x_,
            record.y_,
            paint.operation_,
            paint.opacity_);
        return;
    }

    /*
     * The backdrop replaces the underlying pixels within the group. Its contribution
     * and the foreground share a single opacity and clip interpolation.
     */
    const auto pixels       = content.Pixels();
    const auto parentPixels = parent.Pixels();
    const auto backdrop     = record.background_
                                  ? std::span<const std::uint32_t>(record.background_->Pixels())
                                  : std::span<const std::uint32_t>{};
    const auto width        = static_cast<std::size_t>(content.Width());
    const auto stride       = parent.StridePixels();

    /*
     * Scan conversion emits constant-coverage stretches directly. Avoid allocating
     * and reading a second raster for a clip that will only be consumed once.
     */
    /**
     * @brief Applies coverage and compositing to corresponding spans of a saved layer.
     * @param region Bounds in layer-local pixels.
     * @param mask Geometric layer coverage.
     */
    auto compose = [&](Detail::RasterBounds region, unsigned mask) {
        const unsigned coverage = (mask * paint.opacity_ + 127) / 255;
        const auto     count    = static_cast<std::size_t>(region.right_ - region.left_);
        for (int y = region.top_; y < region.bottom_; ++y) {
            const auto offset = y * width + region.left_;
            const auto src    = pixels.subspan(offset, count);
            const auto dst =
                parentPixels.subspan((record.y_ + y) * stride + record.x_ + region.left_, count);
            if (backdrop.empty()) {
                Detail::CompositeImageSpan(dst, src, coverage, paint.operation_);
            } else if (coverage == 255) {
                /*
                 * An opaque group replaces the covered backdrop. Both copies
                 * touch one short row, which also allows SIMD foreground blending.
                 */
                std::ranges::copy(backdrop.subspan(offset, count), dst.begin());
                Detail::CompositeImageSpan(dst, src, coverage, paint.operation_);
            } else {
                for (std::size_t x = 0; x < count; ++x) {
                    const auto result =
                        Detail::CompositePixel(backdrop[offset + x], src[x], 255, paint.operation_);
                    dst[x] =
                        Detail::CompositePixel(dst[x], result, coverage, BlendOperator::SOURCE);
                }
            }
        }
    };
    const Detail::RasterBounds bounds{0, 0, content.Width(), content.Height()};
    if (!record.output_clip_) {
        compose(bounds, 255);
        return;
    }
    const Path local =
        TransformPath(*record.output_clip_, {.tx_ = -double(record.x_), .ty_ = -double(record.y_)});
    Detail::RasterizePath(
        local,
        bounds,
        FillRule::WINDING,
        paint.antialias_,
        paint.tolerance_,
        &compose,
        [](void* data, Detail::RasterBounds region, unsigned mask) {
            (*static_cast<decltype(compose)*>(data))(region, mask);
        });
}

/**
 * @brief Composites an isolated layer if present and pops the saved state.
 * @return Whether a saved state was available.
 */
bool Canvas::Restore() {
    if (recorder_) [[unlikely]] {
        if (recorder_->saves_.empty()) {
            return false;
        }
        recorder_->Add({Detail::RecordedOp::RESTORE});
        return true;
    }
    if (saved_.empty()) {
        return false;
    }
    if (const auto& layer = saved_.back().second) {
        CompositeLayer(*layer);
    }
    DiscardState();
    return true;
}

/**
 * @brief Restores the saved target and state, dropping any uncomposited content.
 */
void Canvas::DiscardState() noexcept {
    if (recorder_) [[unlikely]] {
        recorder_->Discard();
        return;
    }
    auto& [parent, layer] = saved_.back();
    if (layer) {
        raster_ = layer->target_;
    }
    state_ = std::move(parent);
    saved_.pop_back();
}

}
